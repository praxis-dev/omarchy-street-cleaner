#include "scanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString baseName(const QString &path) {
    return path.section('/', -1).toLower();
}

// The fields of /proc/<pid>/stat after the command name, which may itself
// hold spaces and brackets: split after the last closing bracket.
QList<QByteArray> statFields(const QByteArray &stat) {
    const int end = stat.lastIndexOf(')');
    return end < 0 ? QList<QByteArray>() : stat.mid(end + 2).trimmed().split(' ');
}

}

QString DesktopIndex::stamp(const QStringList &directories) {
    QString stamp;
    for (const auto &directory : directories) {
        const QFileInfo info(directory);
        stamp += directory + "@" + (info.exists() ? QString::number(info.lastModified().toMSecsSinceEpoch()) : "-") + ";";
    }
    return stamp;
}

void DesktopIndex::load(const QStringList &directories, const QString &cacheFile) {
    m_entries.clear();
    m_byKey.clear();

    const QString current = stamp(directories);
    if (!cacheFile.isEmpty()) {
        const QJsonObject cache = QJsonDocument::fromJson(readFile(cacheFile)).object();
        if (cache.value("version").toInt() == 1 && cache.value("stamp").toString() == current) {
            for (const auto &item : cache.value("entries").toArray()) {
                const QJsonArray fields = item.toArray();
                m_entries.append({fields.at(0).toString(), fields.at(1).toString(), fields.at(2).toString()});
            }
            const QJsonObject keys = cache.value("keys").toObject();
            for (auto it = keys.begin(); it != keys.end(); ++it)
                m_byKey.insert(it.key(), it.value().toInt());
            return;
        }
    }

    QSet<QString> seen;
    for (const auto &directory : directories) {
        const auto files = QDir(directory).entryList({"*.desktop"}, QDir::Files, QDir::Name);
        for (const auto &fileName : files) {
            // An entry in an earlier folder replaces the same file name later
            // on, also when it is there only to hide the later one.
            const QString id = fileName.chopped(8);
            if (seen.contains(id))
                continue;
            seen.insert(id);

            QHash<QString, QString> values;
            bool inEntry = false;
            const auto lines = QString::fromUtf8(readFile(directory + "/" + fileName)).split('\n');
            for (const auto &raw : lines) {
                const QString line = raw.trimmed();
                if (line.startsWith('[')) {
                    inEntry = line == "[Desktop Entry]";
                    continue;
                }
                const int equals = line.indexOf('=');
                if (inEntry && equals > 0 && !line.startsWith('#'))
                    values.insert(line.left(equals).trimmed(), line.mid(equals + 1).trimmed());
            }
            if (values.value("Type") != "Application" || values.value("NoDisplay") == "true"
                || values.value("Hidden") == "true" || values.value("Terminal") == "true")
                continue;

            // The command is the first word that is not `env` or a VAR=value.
            QString command;
            const auto words = values.value("Exec").split(' ', Qt::SkipEmptyParts);
            for (const auto &word : words) {
                if (word == "env" || word.contains('='))
                    continue;
                command = baseName(QString(word).remove('"'));
                break;
            }

            m_entries.append({id, values.value("Name", id), values.value("Icon")});
            const int position = m_entries.size() - 1;
            QStringList keys{id.toLower(), values.value("StartupWMClass").toLower()};
            // Wrappers start many different apps, so their name says nothing.
            if (command != "flatpak" && command != "sh" && command != "bash")
                keys.append(command);
            for (const auto &key : keys)
                if (!key.isEmpty() && !m_byKey.contains(key))
                    m_byKey.insert(key, position);
        }
    }

    if (cacheFile.isEmpty())
        return;
    QJsonArray entries;
    for (const auto &entry : m_entries)
        entries.append(QJsonArray{entry.id, entry.name, entry.icon});
    QJsonObject keys;
    for (auto it = m_byKey.constBegin(); it != m_byKey.constEnd(); ++it)
        keys.insert(it.key(), it.value());
    QDir().mkpath(QFileInfo(cacheFile).absolutePath());
    QSaveFile file(cacheFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{"version", 1}, {"stamp", current}, {"entries", entries}, {"keys", keys}})
                       .toJson(QJsonDocument::Compact));
        file.commit();
    }
}

const DesktopEntry *DesktopIndex::find(const QStringList &keys) const {
    for (const auto &key : keys) {
        const auto it = m_byKey.constFind(key.toLower());
        if (it != m_byKey.constEnd())
            return &m_entries.at(it.value());
    }
    return nullptr;
}

QStringList DesktopIndex::standardDirectories() {
    QStringList roots{qEnvironmentVariable("XDG_DATA_HOME", QDir::homePath() + "/.local/share")};
    roots += qEnvironmentVariable("XDG_DATA_DIRS", "/usr/local/share:/usr/share").split(':', Qt::SkipEmptyParts);
    roots += {QDir::homePath() + "/.local/share/flatpak/exports/share", "/var/lib/flatpak/exports/share"};
    QStringList directories;
    for (const auto &root : roots)
        directories.append(QDir::cleanPath(root) + "/applications");
    directories.removeDuplicates();
    return directories;
}

QList<ProcessInfo> Scanner::readProcesses(const QString &procRoot, uint userId) {
    QList<ProcessInfo> processes;
    // Plain system calls for the walk: a machine runs hundreds of processes
    // and nearly all are dropped here, after one stat and one small read.
    const QByteArray root = QFile::encodeName(procRoot);
    DIR *directoryHandle = opendir(root.constData());
    if (!directoryHandle)
        return processes;
    const int rootFd = dirfd(directoryHandle);
    while (const dirent *item = readdir(directoryHandle)) {
        if (item->d_name[0] < '1' || item->d_name[0] > '9')
            continue;
        struct stat owner;
        if (fstatat(rootFd, item->d_name, &owner, 0) != 0 || owner.st_uid != userId)
            continue;

        // The unit comes first: most processes are services and shells, and
        // nothing more is read about those.
        char path[280], buffer[1024];
        snprintf(path, sizeof path, "%s/cgroup", item->d_name);
        const int fd = openat(rootFd, path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        const ssize_t size = read(fd, buffer, sizeof buffer);
        close(fd);
        QString unit;
        for (const auto &line : QByteArray::fromRawData(buffer, size > 0 ? size : 0).split('\n'))
            if (line.startsWith("0::"))
                unit = QString::fromUtf8(line.mid(3)).trimmed();
        if (!isAppUnit(unit))
            continue;

        const qint64 pid = QByteArray(item->d_name).toLongLong();
        const QString directory = procRoot + "/" + QString::fromLatin1(item->d_name);
        const QByteArray stat = readFile(directory + "/stat");
        const auto fields = statFields(stat);
        if (fields.size() < 20)
            continue;

        ProcessInfo process;
        process.pid = pid;
        process.unit = unit;
        process.parent = fields.at(1).toLongLong();
        process.startTicks = fields.at(19).toULongLong();
        // Time spent on the processor so far, in user code and in the kernel.
        process.cpuTicks = fields.at(11).toULongLong() + fields.at(12).toULongLong();
        process.comm = QString::fromUtf8(stat.mid(stat.indexOf('(') + 1, stat.lastIndexOf(')') - stat.indexOf('(') - 1));
        process.exe = QFile::symLinkTarget(directory + "/exe").remove(" (deleted)");
        for (const auto &argument : readFile(directory + "/cmdline").split('\0'))
            if (!argument.isEmpty())
                process.argv.append(QString::fromUtf8(argument));
        // The app's own memory, in RAM or pushed out to swap: roughly what
        // quitting gives back. Shared program files are left out.
        for (const auto &line : readFile(directory + "/status").split('\n'))
            if (line.startsWith("RssAnon:") || line.startsWith("VmSwap:"))
                process.memoryKb += line.mid(line.indexOf(':') + 1).trimmed().split(' ').value(0).toLongLong();
        processes.append(process);
    }
    closedir(directoryHandle);
    return processes;
}

SystemInfo Scanner::systemInfo(const QString &procRoot, long ticksPerSecond) {
    SystemInfo info;
    qint64 available = 0;
    for (const auto &line : readFile(procRoot + "/meminfo").split('\n')) {
        const qint64 value = line.mid(line.indexOf(':') + 1).trimmed().split(' ').value(0).toLongLong();
        if (line.startsWith("MemTotal:"))
            info.memoryTotalKb = value;
        else if (line.startsWith("MemAvailable:"))
            available = value;
    }
    info.memoryUsedKb = qMax(0LL, info.memoryTotalKb - available);

    int cores = 0;
    for (const auto &line : readFile(procRoot + "/stat").split('\n')) {
        if (!line.startsWith("cpu"))
            break;
        const auto fields = line.simplified().split(' ');
        if (fields.value(0) != "cpu") {
            ++cores;
            continue;
        }
        // Everything but idle and waiting for the disk is work.
        double ticks = 0;
        for (int i = 1; i < fields.size() && i <= 8; ++i)
            if (i != 4 && i != 5)
                ticks += fields.at(i).toDouble();
        info.cpuBusySeconds = ticks / ticksPerSecond;
    }
    info.cores = qMax(1, cores);
    return info;
}

double Scanner::uptime(const QString &procRoot) {
    return readFile(procRoot + "/uptime").split(' ').value(0).toDouble();
}

quint64 Scanner::startTicks(const QString &procRoot, qint64 pid) {
    const auto fields = statFields(readFile(procRoot + "/" + QString::number(pid) + "/stat"));
    return fields.size() < 20 ? 0 : fields.at(19).toULongLong();
}

QList<CatalogEntry> Scanner::loadCatalog(const QString &path) {
    QList<CatalogEntry> catalog;
    const auto items = QJsonDocument::fromJson(readFile(path)).array();
    for (const auto &item : items) {
        const QJsonObject object = item.toObject();
        CatalogEntry entry{object.value("id").toString(), object.value("name").toString(),
                           object.value("habit").toString(), {}};
        for (const auto &match : object.value("match").toArray())
            entry.match.append(match.toString().toLower());
        if (!entry.id.isEmpty())
            catalog.append(entry);
    }
    return catalog;
}

// Apps started from the launcher run in a scope named app-…, and apps
// started over D-Bus (Telegram) in a service under an app-dbus… slice.
// Everything else under the session is a service someone set up on purpose.
bool Scanner::isAppUnit(const QString &unit) {
    const QString last = unit.section('/', -1);
    return (last.startsWith("app-") && last.endsWith(".scope")) || unit.contains("/app-dbus");
}

// The app name systemd was given for the unit, when there is one.
QString Scanner::unitKey(const QString &unit) {
    QString last = unit.section('/', -1);
    static const QRegularExpression escape(R"(\\x([0-9a-fA-F]{2}))");
    for (auto match = escape.match(last); match.hasMatch(); match = escape.match(last))
        last.replace(match.capturedStart(), match.capturedLength(), QChar(match.captured(1).toInt(nullptr, 16)));
    static const QRegularExpression scope(R"(^app-(?:Hyprland-|flatpak-|gnome-|KDE-)?(.+)-[0-9a-f]+\.scope$)");
    static const QRegularExpression service(R"(^dbus-:[0-9.]+-(.+)@\d+\.service$)");
    for (const auto &expression : {scope, service}) {
        const auto match = expression.match(last);
        if (match.hasMatch())
            return match.captured(1).toLower();
    }
    return {};
}

QStringList Scanner::processKeys(const ProcessInfo &process) {
    QStringList keys{baseName(process.exe), baseName(process.argv.value(0)), process.comm.toLower()};
    // A script or an Electron bundle is named by its first argument, not by
    // the interpreter that runs it.
    static const QRegularExpression interpreter(R"(^(python[\d.]*|bash|sh|node|electron\d*|java)$)");
    if (interpreter.match(keys.first()).hasMatch()) {
        for (const auto &argument : process.argv.mid(1)) {
            if (argument.startsWith('-'))
                continue;
            keys.append(QFileInfo(argument).completeBaseName().toLower());
            keys.append(baseName(QFileInfo(argument).path()));
            break;
        }
    }
    keys.removeAll(QString());
    keys.removeDuplicates();
    return keys;
}

QList<AppGroup> Scanner::group(const QList<ProcessInfo> &processes, const QSet<qint64> &windowPids,
                               const QSet<qint64> &trayPids, const DesktopIndex &index,
                               const QList<CatalogEntry> &catalog, double uptimeSeconds, long ticksPerSecond) {
    // Launching puts an app in one unit, but Chromium and Electron apps then
    // move their main process into a unit of their own and leave the early
    // helpers behind. So an app is every app unit joined by parent and child.
    QList<ProcessInfo> members;
    QHash<qint64, int> position;
    for (const auto &process : processes) {
        if (!isAppUnit(process.unit))
            continue;
        position.insert(process.pid, members.size());
        members.append(process);
    }
    QList<int> root(members.size());
    for (int i = 0; i < root.size(); ++i)
        root[i] = i;
    auto find = [&](int i) {
        while (root[i] != i)
            i = root[i] = root[root[i]];
        return i;
    };
    // An app started from inside another app (ChatGPT opened by a download
    // in Chromium) begins in that app's unit and is its child, but it is an
    // app of its own. Chromium and Electron apps give themselves away: the
    // main process sits in a unit numbered with its own process id. Such a
    // process owns itself and everything started under it, and nothing it
    // owns is joined to the app above.
    static const QRegularExpression numbered(R"(-(\d+)\.scope$)");
    auto unitPid = [&](const ProcessInfo &process) {
        return numbered.match(process.unit).captured(1).toLongLong();
    };
    QList<int> owner(members.size(), -1);
    for (int i = 0; i < members.size(); ++i) {
        int at = i;
        for (int steps = 0; steps < 64 && at >= 0; ++steps) {
            if (unitPid(members[at]) == members[at].pid) {
                owner[i] = at;
                break;
            }
            at = position.value(members[at].parent, -1);
        }
    }
    // A helper that left its parent on purpose (the file system an AppImage
    // runs from, a crash reporter) has no app above it, but it still sits in
    // the unit the app was launched in. It belongs to the app that has other
    // processes in that unit and started last before it; an app started
    // later from inside the unit (ChatGPT in Chromium's) is not its app.
    QHash<QString, QList<int>> ownersOfUnit;
    for (int i = 0; i < members.size(); ++i) {
        if (owner[i] >= 0 && !ownersOfUnit[members[i].unit].contains(owner[i]))
            ownersOfUnit[members[i].unit].append(owner[i]);
    }
    QList<int> adopter(members.size(), -1);
    for (int i = 0; i < members.size(); ++i) {
        if (owner[i] >= 0)
            continue;
        int top = i;
        for (int steps = 0; steps < 64; ++steps) {
            const int parent = position.value(members[top].parent, -1);
            if (parent < 0)
                break;
            top = parent;
        }
        for (const int candidate : ownersOfUnit.value(members[top].unit)) {
            if (members[candidate].startTicks > members[top].startTicks)
                continue;
            if (adopter[i] < 0 || members[candidate].startTicks > members[adopter[i]].startTicks)
                adopter[i] = candidate;
        }
    }
    QHash<QString, int> firstOfUnit;
    for (int i = 0; i < members.size(); ++i) {
        if (owner[i] >= 0)
            root[find(i)] = find(owner[i]);
        else if (adopter[i] >= 0)
            root[find(i)] = find(adopter[i]);
        // Unit mates belong together when the same app owns them; one that
        // lost its parent goes to the app its unit is numbered after.
        const QString mates = members[i].unit + "#" + QString::number(owner[i] >= 0 ? owner[i] : adopter[i]);
        const auto unit = firstOfUnit.constFind(mates);
        if (unit == firstOfUnit.constEnd())
            firstOfUnit.insert(mates, i);
        else
            root[find(i)] = find(unit.value());
        const int named = owner[i] < 0 ? position.value(unitPid(members[i]), -1) : -1;
        if (named >= 0)
            root[find(i)] = find(named);
        // A parent joins its child unless another app owns the parent: the
        // script that started an app is part of it, the app that started
        // another app is not.
        const int parent = position.value(members[i].parent, -1);
        if (parent >= 0 && (owner[parent] < 0 || owner[parent] == owner[i]))
            root[find(i)] = find(parent);
    }
    QMap<int, QList<ProcessInfo>> units;
    for (int i = 0; i < members.size(); ++i)
        units[find(i)].append(members[i]);

    QList<AppGroup> groups;
    for (auto it = units.constBegin(); it != units.constEnd(); ++it) {
        AppGroup group;
        group.processes = it.value();

        QSet<qint64> pids;
        for (const auto &process : group.processes)
            pids.insert(process.pid);

        // The app itself is the oldest process whose parent is outside the
        // unit; the rest are its helpers.
        const ProcessInfo *main = nullptr;
        quint64 oldest = 0;
        for (const auto &process : group.processes) {
            group.memoryKb += process.memoryKb;
            group.cpuTicks += process.cpuTicks;
            if (!pids.contains(process.parent))
                group.roots.append(process.pid);
            group.window = group.window || windowPids.contains(process.pid);
            group.tray = group.tray || trayPids.contains(process.pid);
            if (oldest == 0 || process.startTicks < oldest)
                oldest = process.startTicks;
            if (!pids.contains(process.parent) && (!main || process.startTicks < main->startTicks))
                main = &process;
        }
        if (!main)
            main = &group.processes.first();
        group.unit = main->unit;
        group.seconds = qMax(0.0, uptimeSeconds - double(oldest) / ticksPerSecond);

        QStringList keys = processKeys(*main);
        const QString named = unitKey(group.unit);
        if (!named.isEmpty())
            keys.append(named);

        const DesktopEntry *entry = index.find(keys);
        if (entry) {
            group.key = entry->id;
            group.desktopId = entry->id;
            group.name = entry->name;
            group.icon = entry->icon;
            keys.prepend(entry->id.toLower());
        }
        // Keys go from the most to the least certain, so the first key that
        // names a known app decides (ChatGPT's unit is named after Chromium).
        const CatalogEntry *known = nullptr;
        for (const auto &key : keys) {
            for (const auto &candidate : catalog)
                if (!known && candidate.match.contains(key))
                    known = &candidate;
        }
        if (known) {
            group.catalogId = known->id;
            group.habit = known->habit;
            if (!entry) {
                group.key = known->id;
                group.name = known->name;
            }
        }
        groups.append(group);
    }
    return groups;
}
