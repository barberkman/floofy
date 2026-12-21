#pragma once

#include "MasterSession.h"

#include <QHash>
#include <QUdpSocket>

namespace floofy {

// The master's network side: one session per slave, one UDP socket for all mouse traffic, and
// the routing of input from the hook thread to the slave it is meant for. Lives on the
// network thread; everything is called through queued connections.
class MasterHub : public QObject
{
    Q_OBJECT

public:
    explicit MasterHub(OutQueue *queue, QObject *parent = nullptr);

public slots:
    // The slaves to stay connected to. An empty list disconnects from all of them.
    void setSlaves(const QList<floofy::SlaveConfig> &slaves);
    // Sends whatever the hook thread queued. Invoked whenever the queue becomes non-empty.
    void flush();
    // One connection attempt with these settings, reported through testFinished().
    void test(int requestId, const floofy::SlaveConfig &config);

signals:
    void statusChanged(int id, const floofy::SlaveStatus &status);
    void connectedChanged(int id, bool connected);
    void testFinished(int requestId, const floofy::TestResult &result);

private:
    void onDatagrams();
    void onTailTimer();
    void remove(int id);

    OutQueue *m_queue;
    QUdpSocket m_udp;
    QHash<int, MasterSession *> m_sessions;
    QList<MasterSession *> m_tests;
    QTimer m_tailTimer;
};

} // namespace floofy
