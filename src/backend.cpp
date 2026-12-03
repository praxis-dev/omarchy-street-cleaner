#include "backend.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <csignal>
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

QString iconFromTheme(const QString &name) {
    if (name.isEmpty())
        return {};
    if (name.startsWith('/'))
        return QFile::exists(name) ? "file://" + name : QString();
    return QIcon::hasThemeIcon(name) ? "image://appicon/" + name : QString();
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
    if (m_options.hyprctl.isEmpty())
        m_options.hyprctl = QStandardPaths::findExecutable("hyprctl");
    if (m_options.configDirectory.isEmpty())
        m_options.configDirectory =
            QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/street-cleaner";
    if (!m_options.trayPids)
        m_options.trayPids = trayPidsFromBus;
    if (!m_options.sendSignal)
        m_options.sendSignal = [](qint64 pid, int signal) { return ::kill(pid_t(pid), signal) == 0; };
    if (!m_options.resolveIcon)
        m_options.resolveIcon = iconFromTheme;

    m_catalog = Scanner::loadCatalog(m_options.catalogPath);
    loadAllowed();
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
    if (m_options.hyprctl.isEmpty())
        return false;
    for (const auto &what : {"clients", "layers"}) {
        QProcess process;
        process.start(m_options.hyprctl, {"-j", what});
        if (!process.waitForFinished(1500) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
            return false;
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(process.readAllStandardOutput(), &error);
        if (error.error != QJsonParseError::NoError)
            return false;
        collectPids(document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object()), pids);
    }
    return true;
}

void Backend::refresh() {
    QVariantList leftovers, known;
    QString problem;
    QList<AppGroup> groups;

    DesktopIndex index;
    index.load(m_options.desktopDirectories);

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
    const long ticksPerSecond = sysconf(_SC_CLK_TCK);

    // Share of one processor core since the last look, in percent; -1 on the
    // first look, when there is nothing to compare with.
    QHash<QString, QPair<double, qint64>> cpuNow;
    QHash<QString, int> cpuShare;
    for (const auto &group : groups) {
        const double seconds = double(group.cpuTicks) / ticksPerSecond;
        const qint64 at = now.toMSecsSinceEpoch();
        cpuNow.insert(group.unit, {seconds, at});
        const auto before = m_cpu.constFind(group.unit);
        if (before != m_cpu.constEnd() && at > before->second)
            cpuShare.insert(group.unit, qRound(qMax(0.0, seconds - before->first) * 100000.0 / (at - before->second)));
    }
    m_cpu = cpuNow;

    QSet<QString> present;
    for (const auto &group : groups) {
        present.insert(group.unit);
        if (group.window || group.key.isEmpty() || group.seconds < graceSeconds)
            continue;
        const qint64 waited = m_asked.contains(group.unit) ? m_asked.value(group.unit).secsTo(now) : -1;
        QVariantMap row;
        row["unit"] = group.unit;
        row["key"] = group.key;
        row["name"] = group.name;
        row["icon"] = m_options.resolveIcon(group.icon);
        // Rounded so that a list nobody touched does not redraw every poll.
        row["megabytes"] = int(group.memoryKb / 1024 / 10 * 10);
        row["minutes"] = int(group.seconds / 60);
        row["cpu"] = cpuShare.value(group.unit, -1);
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
        int cpu = -1;
        for (const auto &group : groups) {
            if (group.catalogId != entry.id)
                continue;
            memoryKb += group.memoryKb;
            cpuSeconds += double(group.cpuTicks) / ticksPerSecond;
            if (cpuShare.contains(group.unit))
                cpu = qMax(cpu, 0) + cpuShare.value(group.unit);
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
    if (leftovers == m_leftovers && known == m_known && problem == m_problem)
        return;
    m_leftovers = leftovers;
    m_known = known;
    m_problem = problem;
    emit changed();
}

void Backend::signalUnit(const QString &unit, int signal) {
    for (const auto &group : m_groups) {
        if (group.unit != unit)
            continue;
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
