#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <functional>

#include "scanner.h"

// Where the backend looks and how it acts; tests replace every part.
struct BackendOptions {
    QString procRoot = "/proc";
    QStringList desktopDirectories;
    // Set to ask this program for the windows; left empty, Hyprland's own
    // socket is asked directly, which starts no process.
    QString hyprctl;
    QString hyprlandSocket;
    QString configDirectory;
    QString cacheDirectory;
    QString catalogPath = ":/catalog.json";
    std::function<QSet<qint64>()> trayPids;
    std::function<bool(qint64, int)> sendSignal;
    std::function<QString(const QString &)> resolveIcon;
    std::function<bool(const QString &)> launch;
    bool poll = true;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList leftovers READ leftovers NOTIFY changed)
    Q_PROPERTY(QVariantList known READ known NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    Q_PROPERTY(int sweepable READ sweepable NOTIFY changed)
    Q_PROPERTY(QVariantMap system READ system NOTIFY changed)
    Q_PROPERTY(bool background READ background WRITE setBackground NOTIFY backgroundChanged)
    Q_PROPERTY(bool autokill READ autokill WRITE setAutokill NOTIFY backgroundChanged)
    Q_PROPERTY(bool watching READ watching WRITE setWatching NOTIFY watchingChanged)

public:
    explicit Backend(const BackendOptions &options = {}, QObject *parent = nullptr);

    QVariantList leftovers() const { return m_leftovers; }
    QVariantList known() const { return m_known; }
    QString problem() const { return m_problem; }
    int sweepable() const;
    // Memory and processor of the whole machine: memoryTotalMb, memoryUsedMb,
    // cores, cpu (percent of all cores, -1 at the first look), cpuBusySeconds.
    QVariantMap system() const { return m_system; }

    // Whether Street Cleaner keeps its icon in the bar after the window is
    // closed. The bar panel reads the same file and hides when this is off.
    bool background() const { return m_background; }
    void setBackground(bool background);

    // Whether the bar panel quits an app by itself once its last window has
    // been closed. The panel does the work, so it needs `background` on.
    bool autokill() const { return m_autokill; }
    void setAutokill(bool autokill);
    // The units of the apps that have a window right now. The panel
    // remembers them, to tell an app whose window was closed from one that
    // never had a window.
    QStringList windowed() const { return m_windowed; }

    // Looks every two seconds while someone is watching the window, and
    // seldom while it sits behind other windows.
    bool watching() const { return m_watching; }
    void setWatching(bool watching);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void quit(const QString &unit);
    Q_INVOKABLE void forceQuit(const QString &unit);
    Q_INVOKABLE void sweep();
    // Once an app that was asked to quit is gone, asks the helpers it left
    // behind to quit too. True while some app is still on its way out.
    bool finishQuits();
    // Starts the app from its launcher entry, which for an app that is
    // already running brings its window back.
    Q_INVOKABLE bool open(const QString &desktopId);
    Q_INVOKABLE void setAllowed(const QString &key, bool allowed);

    // An app younger than this may simply not have opened its window yet.
    static constexpr int graceSeconds = 8;
    // How long an app gets to quit by itself before force quit is offered.
    static constexpr int patienceSeconds = 5;

signals:
    void changed();
    void backgroundChanged();
    void watchingChanged();

private:
    bool readWindowPids(QSet<qint64> &pids) const;
    QByteArray askHyprland(const QString &what, bool &ok) const;
    void loadSettings();
    void signalUnit(const QString &unit, int signal);
    void loadAllowed();
    void saveAllowed() const;

    BackendOptions m_options;
    QList<CatalogEntry> m_catalog;
    QList<AppGroup> m_groups;
    QSet<QString> m_allowed;
    QHash<QString, QDateTime> m_asked;
    // Apps asked to quit: their main processes and their helpers, as
    // (process id, start time) pairs.
    struct Leaving { QList<QPair<qint64, quint64>> roots, helpers; };
    QList<Leaving> m_leaving;
    // Processor time of each app at the last look, to tell its current share.
    QHash<QString, QPair<double, qint64>> m_cpu;
    QVariantList m_leftovers;
    QVariantList m_known;
    QString m_problem;
    QTimer m_timer;
    DesktopIndex m_index;
    QString m_indexStamp;
    QVariantMap m_system;
    QPair<double, qint64> m_systemCpu{-1, 0};
    bool m_background = true;
    bool m_autokill = false;
    QStringList m_windowed;
    void saveSettings() const;
    bool m_watching = true;
};
