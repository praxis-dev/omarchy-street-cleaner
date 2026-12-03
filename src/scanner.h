#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

// One running process, as read from /proc.
struct ProcessInfo {
    qint64 pid = 0;
    qint64 parent = 0;
    quint64 startTicks = 0;
    qint64 memoryKb = 0;
    quint64 cpuTicks = 0;
    QString comm;
    QString exe;
    QStringList argv;
    QString unit;
};

// One launcher entry (.desktop file) the user can see in the app list.
struct DesktopEntry {
    QString id;
    QString name;
    QString icon;
};

class DesktopIndex {
public:
    void load(const QStringList &directories);
    const DesktopEntry *find(const QStringList &keys) const;
    static QStringList standardDirectories();

private:
    QList<DesktopEntry> m_entries;
    QHash<QString, int> m_byKey;
};

// An app known for staying after its window is closed.
struct CatalogEntry {
    QString id;
    QString name;
    QString habit;
    QStringList match;
};

// The processes of one launched app: systemd puts each launch in its own
// unit, so the unit is the app, helpers and all.
struct AppGroup {
    QString unit;
    QString key;
    QString name;
    QString icon;
    QString catalogId;
    QString habit;
    QList<ProcessInfo> processes;
    // The processes started from outside the app: the app itself, as
    // opposed to the helpers it started.
    QList<qint64> roots;
    qint64 memoryKb = 0;
    quint64 cpuTicks = 0;
    qint64 seconds = 0;
    bool window = false;
    bool tray = false;
};

namespace Scanner {
QList<ProcessInfo> readProcesses(const QString &procRoot, uint userId);
double uptime(const QString &procRoot);
quint64 startTicks(const QString &procRoot, qint64 pid);
QList<CatalogEntry> loadCatalog(const QString &path);
bool isAppUnit(const QString &unit);
QString unitKey(const QString &unit);
QStringList processKeys(const ProcessInfo &process);
QList<AppGroup> group(const QList<ProcessInfo> &processes, const QSet<qint64> &windowPids,
                      const QSet<qint64> &trayPids, const DesktopIndex &index,
                      const QList<CatalogEntry> &catalog, double uptimeSeconds, long ticksPerSecond);
}
