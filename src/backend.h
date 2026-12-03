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
    QString hyprctl;
    QString configDirectory;
    QString catalogPath = ":/catalog.json";
    std::function<QSet<qint64>()> trayPids;
    std::function<bool(qint64, int)> sendSignal;
    std::function<QString(const QString &)> resolveIcon;
    bool poll = true;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList leftovers READ leftovers NOTIFY changed)
    Q_PROPERTY(QVariantList known READ known NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    Q_PROPERTY(int sweepable READ sweepable NOTIFY changed)

public:
    explicit Backend(const BackendOptions &options = {}, QObject *parent = nullptr);

    QVariantList leftovers() const { return m_leftovers; }
    QVariantList known() const { return m_known; }
    QString problem() const { return m_problem; }
    int sweepable() const;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void quit(const QString &unit);
    Q_INVOKABLE void forceQuit(const QString &unit);
    Q_INVOKABLE void sweep();
    Q_INVOKABLE void setAllowed(const QString &key, bool allowed);

    // An app younger than this may simply not have opened its window yet.
    static constexpr int graceSeconds = 8;
    // How long an app gets to quit by itself before force quit is offered.
    static constexpr int patienceSeconds = 5;

signals:
    void changed();

private:
    bool readWindowPids(QSet<qint64> &pids) const;
    void signalUnit(const QString &unit, int signal);
    void loadAllowed();
    void saveAllowed() const;

    BackendOptions m_options;
    QList<CatalogEntry> m_catalog;
    QList<AppGroup> m_groups;
    QSet<QString> m_allowed;
    QHash<QString, QDateTime> m_asked;
    // Processor time of each app at the last look, to tell its current share.
    QHash<QString, QPair<double, qint64>> m_cpu;
    QVariantList m_leftovers;
    QVariantList m_known;
    QString m_problem;
    QTimer m_timer;
};
