#pragma once

#include "Link.h"
#include "Types.h"
#include "core/MouseChannel.h"
#include "core/OutQueue.h"

#include <QList>
#include <QObject>
#include <QTimer>

class QTcpSocket;
class QUdpSocket;

namespace floofy {

// The master's side of one slave: connects, keeps the connection alive with pings, measures
// it, and sends that slave its input. As a probe (the Test button) it makes one attempt,
// measures, reports and stops. Lives on the network thread.
class MasterSession : public QObject
{
    Q_OBJECT

public:
    MasterSession(const SlaveConfig &config, QUdpSocket *udp, bool probe, QObject *parent = nullptr);
    ~MasterSession() override;

    const SlaveConfig &config() const { return m_config; }
    bool isConnected() const { return m_status.state == SlaveStatus::Connected; }

    void start();
    void send(const OutEvent &event);
    // Re-sends the last position if the mouse has stopped, in case that datagram was lost.
    // Returns true while a re-send is still pending.
    bool sendTail(quint64 now);
    // True when the datagram was this slave's answer to a probe.
    bool handleDatagram(const QByteArray &datagram);

signals:
    void statusChanged(int id, const floofy::SlaveStatus &status);
    void connectedChanged(int id, bool connected);
    void testFinished(const floofy::TestResult &result);

private:
    void connectNow();
    void onLinkReady();
    void onMessage(const Message &message);
    void onPingTimer();
    void drop(ConnectError error);
    void sendMove(qint32 x, qint32 y);
    void finishTest();
    void publish();

    SlaveConfig m_config;
    QUdpSocket *m_udp;
    bool m_probe;

    QTcpSocket *m_socket = nullptr; // while connecting; the link owns it afterwards
    Link *m_link = nullptr;
    QHostAddress m_peer;
    QTimer m_attemptTimer; // connect + handshake must finish in time
    QTimer m_retryTimer;
    QTimer m_pingTimer;

    SlaveStatus m_status;
    MouseSealer m_sealer;
    MouseOpener m_opener;
    quint64 m_connectedAt = 0;
    quint64 m_lastPong = 0;
    quint64 m_lastEcho = 0;
    QList<double> m_rtts;        // one per pong, about ten seconds' worth
    QList<double> m_mouseDelays;

    bool m_tailPending = false;
    quint64 m_lastMoveAt = 0;
    qint32 m_lastX = 0;
    qint32 m_lastY = 0;
};

} // namespace floofy
