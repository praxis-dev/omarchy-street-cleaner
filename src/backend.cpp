#include "backend.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <csignal>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

// The processes that own a tray icon, asked from the bar's tray.
QSet<qint64> trayPidsFromBus() {
    QSet<qint64> pids;
    auto bus = QDBusConnection::sessionBus();
    QDBusInterface watcher("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
                           "org.freedesktop.DBus.Properties", bus);
    watcher.setTimeout(400);
    const QDBusReply<QDBusVariant> reply =
        watcher.call("Get", "org.kde.StatusNotifierWatcher", "RegisteredStatusNotifierItems");
    if (!reply.isValid())
        return pids;
    const auto items = reply.value().variant().toStringList();
    for (const auto &item : items) {
        const QDBusReply<uint> pid = bus.interface()->servicePid(item.section('/', 0, 0));
        if (pid.isValid())
            pids.insert(pid.value());
    }
    return pids;
}

void collectPids(const QJsonValue &value, QSet<qint64> &pids) {
    if (value.isArray()) {
        for (const auto &item : value.toArray())
            collectPids(item, pids);
    } else if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (it.key() == "pid" && it.value().toInteger() > 0)
                pids.insert(it.value().toInteger());
            else
                collectPids(it.value(), pids);
        }
    }
}

}

Backend::Backend(const BackendOptions &options, QObject *parent) : QObject(parent), m_options(options) {
    if (m_options.desktopDirectories.isEmpty())
        m_options.desktopDirectories = DesktopIndex::standardDirectories();
    if (m_options.hyprctl.isEmpty() && m_options.hyprlandSocket.isEmpty()) {
        const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
        const QString socket = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + signature + "/.socket.sock";
        if (!signature.isEmpty() && QFile::exists(socket))
            m_options.hyprlandSocket = socket;
        else
            m_options.hyprctl = QStandardPaths::findExecutable("hyprctl");
    }
    if (m_options.cacheDirectory.isEmpty())
        m_options.cacheDirectory =
            QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/street-cleaner";
    if (m_options.configDirectory.isEmpty())
        m_options.configDirectory =
            QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/street-cleaner";
    if (!m_options.trayPids)
        m_options.trayPids = trayPidsFromBus;
    if (!m_options.sendSignal)
        m_options.sendSignal = [](qint64 pid, int signal) { return ::kill(pid_t(pid), signal) == 0; };
    if (!m_options.resolveIcon)
        m_options.resolveIcon = [](const QString &name) { return name; };

    m_catalog = Scanner::loadCatalog(m_options.catalogPath);
    loadAllowed();
    loadSettings();
    refresh();

    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, &Backend::refresh);
    if (m_options.poll)
        m_timer.start();
}

int Backend::sweepable() const {
    return std::count_if(m_leftovers.cbegin(), m_leftovers.cend(),
                         [](const QVariant &row) { return !row.toMap().value("allowed").toBool(); });
}

// Everything Hyprland shows for a process: its windows, and its panels and
// overlays, so a launcher or a bar is never taken for a closed app.
bool Backend::readWindowPids(QSet<qint64> &pids) const {
    for (const auto &what : {"clients", "layers"}) {
        bool ok = false;
        const QByteArray answer = askHyprland(what, ok);
        if (!ok)
            return false;
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(answer, &error);
        if (error.error != QJsonParseError::NoError)
            return false;
        collectPids(document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object()), pids);
    }
    return true;
}

QByteArray Backend::askHyprland(const QString &what, bool &ok) const {
    ok = false;
    if (!m_options.hyprlandSocket.isEmpty()) {
        // One request per connection; Hyprland answers and hangs up. A plain
        // socket, so the command program needs no network library.
        const QByteArray path = QFile::encodeName(m_options.hyprlandSocket);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (path.size() >= int(sizeof address.sun_path))
            return {};
        memcpy(address.sun_path, path.constData(), path.size());
        const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0)
            return {};
        // Never wait on a compositor that has stopped answering.
        const timeval patience{1, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof patience);
        QByteArray answer;
        const QByteArray request = "j/" + what.toUtf8();
        if (::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof address) == 0
            && ::write(fd, request.constData(), request.size()) == request.size()) {
            char buffer[16384];
            for (ssize_t size; (size = ::read(fd, buffer, sizeof buffer)) > 0;)
                answer.append(buffer, size);
        }
        ::close(fd);
        ok = !answer.isEmpty();
        return answer;
    }
    if (m_options.hyprctl.isEmpty())
        return {};
    QProcess process;
    process.start(m_options.hyprctl, {"-j", what});
    if (!process.waitForFinished(1500) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return {};
    ok = true;
    return process.readAllStandardOutput();
}

void Backend::refresh() {
    finishQuits();
    QVariantList leftovers, known;
    QString problem;
    QList<AppGroup> groups;

    // The launcher entries are read again only after a folder changed.
    const QString stamp = DesktopIndex::stamp(m_options.desktopDirectories);
    if (stamp != m_indexStamp) {
        m_index.load(m_options.desktopDirectories, m_options.cacheDirectory + "/launcher.json");
        m_indexStamp = stamp;
    }
    const DesktopIndex &index = m_index;

    QSet<qint64> windowPids;
    if (!readWindowPids(windowPids)) {
        // Without the window list every running app would look closed, so
        // say so and list nothing rather than guess.
        problem = "hyprland";
    } else {
        const auto processes = Scanner::readProcesses(m_options.procRoot, getuid());
        groups = Scanner::group(processes, windowPids, m_options.trayPids(), index, m_catalog,
                                Scanner::uptime(m_options.procRoot), sysconf(_SC_CLK_TCK));
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const qint64 at = now.toMSecsSinceEpoch();
    const long ticksPerSecond = sysconf(_SC_CLK_TCK);
    const SystemInfo machine = Scanner::systemInfo(m_options.procRoot, ticksPerSecond);

    // Share of the whole processor (all cores) since the last look, in
    // percent with one decimal; -1 on the first look, when there is nothing
    // to compare with.
    auto share = [&](double seconds, const QPair<double, qint64> &before) {
        if (before.first < 0 || at <= before.second)
            return -1.0;
        const double percent = qMax(0.0, seconds - before.first) * 100000.0 / (at - before.second) / machine.cores;
        return qRound(qMin(100.0, percent) * 10) / 10.0;
    };
    QHash<QString, QPair<double, qint64>> cpuNow;
    QHash<QString, double> cpuShare;
    for (const auto &group : groups) {
        const double seconds = double(group.cpuTicks) / ticksPerSecond;
        cpuNow.insert(group.unit, {seconds, at});
        const auto before = m_cpu.constFind(group.unit);
        if (before != m_cpu.constEnd() && at > before->second)
            cpuShare.insert(group.unit, share(seconds, *before));
    }
    m_cpu = cpuNow;

    QVariantMap system;
    system["memoryTotalMb"] = int(machine.memoryTotalKb / 1024);
    system["memoryUsedMb"] = int(machine.memoryUsedKb / 1024 / 10 * 10);
    system["cores"] = machine.cores;
    system["cpu"] = share(machine.cpuBusySeconds, m_systemCpu);
    system["cpuBusySeconds"] = machine.cpuBusySeconds;
    m_systemCpu = {machine.cpuBusySeconds, at};

    QSet<QString> present;
    QStringList windowed;
    for (const auto &group : groups) {
        present.insert(group.unit);
        if (group.window && !group.key.isEmpty())
            windowed.append(group.unit);
        if (group.window || group.key.isEmpty() || group.seconds < graceSeconds)
            continue;
        const qint64 waited = m_asked.contains(group.unit) ? m_asked.value(group.unit).secsTo(now) : -1;
        QVariantMap row;
        row["unit"] = group.unit;
        row["key"] = group.key;
        row["desktop"] = group.desktopId;
        row["name"] = group.name;
        row["icon"] = m_options.resolveIcon(group.icon);
        // Rounded so that a list nobody touched does not redraw every poll.
        row["megabytes"] = int(group.memoryKb / 1024 / 10 * 10);
        row["minutes"] = int(group.seconds / 60);
        row["cpu"] = cpuShare.value(group.unit, -1.0);
        row["cpuSeconds"] = double(group.cpuTicks) / ticksPerSecond;
        row["tray"] = group.tray;
        row["allowed"] = m_allowed.contains(group.key);
        row["closing"] = waited >= 0 && waited < patienceSeconds;
        row["stubborn"] = waited >= patienceSeconds;
        leftovers.append(row);
    }
    m_asked.removeIf([&](const std::pair<const QString &, QDateTime &> &asked) { return !present.contains(asked.first); });

    std::stable_sort(leftovers.begin(), leftovers.end(), [](const QVariant &a, const QVariant &b) {
        const auto left = a.toMap(), right = b.toMap();
        if (left["allowed"].toBool() != right["allowed"].toBool())
            return right["allowed"].toBool();
        return left["megabytes"].toInt() > right["megabytes"].toInt();
    });

    for (const auto &entry : m_catalog) {
        const DesktopEntry *installed = index.find(entry.match);
        QString state = installed ? "stopped" : "absent";
        qint64 memoryKb = 0;
        double cpuSeconds = 0;
        double cpu = -1;
        for (const auto &group : groups) {
            if (group.catalogId != entry.id)
                continue;
            memoryKb += group.memoryKb;
            cpuSeconds += double(group.cpuTicks) / ticksPerSecond;
            if (cpuShare.contains(group.unit))
                cpu = qMax(cpu, 0.0) + cpuShare.value(group.unit);
            if (!group.window && group.seconds >= graceSeconds)
                state = "background";
            else if (state != "background")
                state = "open";
        }
        QVariantMap row;
        row["name"] = installed ? installed->name : entry.name;
        row["icon"] = installed ? m_options.resolveIcon(installed->icon) : QString();
        row["habit"] = entry.habit;
        row["state"] = state;
        row["id"] = entry.id;
        row["megabytes"] = int(memoryKb / 1024 / 10 * 10);
        row["cpu"] = cpu;
        row["cpuSeconds"] = cpuSeconds;
        known.append(row);
    }
    std::stable_sort(known.begin(), known.end(), [](const QVariant &a, const QVariant &b) {
        static const QStringList order{"background", "open", "stopped", "absent"};
        const auto left = a.toMap(), right = b.toMap();
        const int first = order.indexOf(left["state"].toString()), second = order.indexOf(right["state"].toString());
        if (first != second)
            return first < second;
        return left["name"].toString().compare(right["name"].toString(), Qt::CaseInsensitive) < 0;
    });

    m_groups = groups;
    m_windowed = windowed;
    if (leftovers == m_leftovers && known == m_known && problem == m_problem && system == m_system)
        return;
    m_system = system;
    m_leftovers = leftovers;
    m_known = known;
    m_problem = problem;
    emit changed();
}

void Backend::signalUnit(const QString &unit, int signal) {
    for (const auto &group : m_groups) {
        if (group.unit != unit)
            continue;
        if (signal == SIGTERM) {
            Leaving leaving;
            for (const auto &process : group.processes)
                (group.roots.contains(process.pid) ? leaving.roots : leaving.helpers).append({process.pid, process.startTicks});
            m_leaving.append(leaving);
        }
        for (const auto &process : group.processes) {
            // Asking to quit goes to the app itself, which then closes its
            // own helpers. Chromium and Electron apps (Discord) crash when
            // their helpers are taken away under them. Force quit kills all.
            if (signal == SIGTERM && !group.roots.contains(process.pid))
                continue;
            // A process id can be handed to a new process between the scan
            // and the click; the start time tells the two apart.
            if (Scanner::startTicks(m_options.procRoot, process.pid) == process.startTicks)
                m_options.sendSignal(process.pid, signal);
        }
        if (!m_asked.contains(unit))
            m_asked.insert(unit, QDateTime::currentDateTimeUtc());
    }
    refresh();
    QTimer::singleShot(600, this, &Backend::refresh);
}

// Asks the app to quit, as logging out would: it can still save its work.
void Backend::quit(const QString &unit) {
    signalUnit(unit, SIGTERM);
}

void Backend::forceQuit(const QString &unit) {
    signalUnit(unit, SIGKILL);
}

bool Backend::finishQuits() {
    auto alive = [this](const QPair<qint64, quint64> &process) {
        return Scanner::startTicks(m_options.procRoot, process.first) == process.second;
    };
    for (auto it = m_leaving.begin(); it != m_leaving.end();) {
        if (std::any_of(it->roots.cbegin(), it->roots.cend(), alive)) {
            ++it;
            continue;
        }
        // The app is gone, so nothing can crash over a missing helper now.
        for (const auto &helper : it->helpers)
            if (alive(helper))
                m_options.sendSignal(helper.first, SIGTERM);
        it = m_leaving.erase(it);
    }
    return !m_leaving.isEmpty();
}

bool Backend::open(const QString &desktopId) {
    if (desktopId.isEmpty())
        return false;
    if (m_options.launch)
        return m_options.launch(desktopId);
    // The way Omarchy's own launcher starts an app: in its own unit, so it
    // does not live or die with whoever asked.
    const QString entry = desktopId + ".desktop";
    if (!QStandardPaths::findExecutable("uwsm-app").isEmpty())
        return QProcess::startDetached("uwsm-app", {"--", "gtk-launch", entry});
    return QProcess::startDetached("gtk-launch", {entry});
}

void Backend::sweep() {
    const auto rows = m_leftovers;
    for (const auto &row : rows)
        if (!row.toMap().value("allowed").toBool())
            quit(row.toMap().value("unit").toString());
}

void Backend::setAllowed(const QString &key, bool allowed) {
    if (key.isEmpty() || allowed == m_allowed.contains(key))
        return;
    if (allowed)
        m_allowed.insert(key);
    else
        m_allowed.remove(key);
    saveAllowed();
    refresh();
}

void Backend::setBackground(bool background) {
    if (background == m_background)
        return;
    m_background = background;
    saveSettings();
    emit backgroundChanged();
}

void Backend::setAutokill(bool autokill) {
    if (autokill == m_autokill)
        return;
    m_autokill = autokill;
    saveSettings();
    emit backgroundChanged();
}

void Backend::saveSettings() const {
    QDir().mkpath(m_options.configDirectory);
    QSaveFile file(m_options.configDirectory + "/settings.json");
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{"background", m_background}, {"autokill", m_autokill}}).toJson());
        file.commit();
    }
}

void Backend::setWatching(bool watching) {
    if (watching == m_watching)
        return;
    m_watching = watching;
    m_timer.setInterval(watching ? 2000 : 30000);
    if (watching)
        refresh();
    emit watchingChanged();
}

// On unless the file says otherwise, so a first install shows the bar icon.
void Backend::loadSettings() {
    QFile file(m_options.configDirectory + "/settings.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject settings = QJsonDocument::fromJson(file.readAll()).object();
    m_background = settings.value("background").toBool(true);
    // Off unless asked for: quitting apps unasked must be a choice.
    m_autokill = settings.value("autokill").toBool(false);
}

void Backend::loadAllowed() {
    QFile file(m_options.configDirectory + "/allowed.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const auto &key : QJsonDocument::fromJson(file.readAll()).array())
        m_allowed.insert(key.toString());
}

void Backend::saveAllowed() const {
    QStringList keys(m_allowed.cbegin(), m_allowed.cend());
    keys.sort();
    QDir().mkpath(m_options.configDirectory);
    QSaveFile file(m_options.configDirectory + "/allowed.json");
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonArray::fromStringList(keys)).toJson());
    file.commit();
}
