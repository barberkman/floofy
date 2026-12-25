#pragma once

#include "Link.h"
#include "core/MouseChannel.h"

#include <QList>
#include <QObject>
#include <QSize>
#include <QTcpServer>
#include <QTimer>
#include <QUdpSocket>

namespace floofy {

// The slave's network side: listens on one port (TCP and UDP), accepts the master, answers
// its pings and emits its input. Lives on the network thread. The input signals are emitted
// there too; connect the injector directly so nothing queues behind the GUI.
class SlaveSession : public QObject
{
    Q_OBJECT

public:
    explicit SlaveSession(QObject *parent = nullptr);
    ~SlaveSession() override;

    // Video connections are handed over to this thread; see videoLinkReady(). Without one they are
    // refused.
    void setVideoThread(QThread *thread) { m_videoThread = thread; }
    // The port actually listened on (useful when listen() was given port 0).
    quint16 port() const;

public slots:
    // bulkPort: where this PC's BulkListener listens; the master is told.
    void listen(quint16 port, const floofy::SecretKey &key, const QSize &screen, quint16 bulkPort);
    void stop();
    void setScreen(const QSize &screen);

signals:
    void listeningChanged(bool listening, const QString &error);
    void masterChanged(bool connected, const QString &address);
    // The master wants to see this PC's screen and the handshake is done. The link is paused and
    // already lives on the video thread; the receiver owns it, connects to it and calls resume().
    void videoLinkReady(floofy::Link *link);

    void enter(int x, int y);
    void move(int x, int y);
    void button(int button, bool down, int x, int y);
    void wheel(int delta, bool horizontal, int x, int y);
    void key(int scan, int vk, bool down, bool extended);
    void leave();

private:
    // A control connection: the master, or a master's Test button (probe).
    struct Peer
    {
        Link *link = nullptr;
        bool greeted = false; // its Hello arrived
        quint64 connectedAt = 0;
        MouseOpener opener;
        MouseSealer sealer;
    };

    void onNewConnection();
    void onLinkReady(Link *link);
    void onMessage(Link *link, const Message &message);
    void onInput(const Message &message);
    void onDatagrams();
    void onWatchdog();
    void closePeer(Link *link);
    void dropMaster();
    Peer *peer(Link *link);

    QTcpServer m_server;
    QUdpSocket m_udp;
    QTimer m_watchdog;
    QThread *m_videoThread = nullptr;
    SecretKey m_key{};
    QSize m_screen;
    quint16 m_bulkPort = 0;

    QList<Peer> m_peers;      // every open control connection
    Link *m_master = nullptr; // the one that controls this PC
    bool m_entered = false;   // between the master's Enter and Leave
    quint64 m_lastHeard = 0;

    // Mouse delay: arrival spacing minus send spacing, worst value since the last pong.
    quint64 m_previousSent = 0;
    quint64 m_previousArrived = 0;
    quint32 m_worstDelayUs = 0;
};

} // namespace floofy
