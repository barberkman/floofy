#include "SlaveSession.h"

#include "core/Clock.h"

#include <QNetworkDatagram>
#include <QSysInfo>
#include <QTcpSocket>
#include <QThread>

namespace floofy {

namespace {
constexpr quint64 kSilenceLimitUs = 1000 * 1000;   // master silent for this long: it is gone
constexpr quint64 kHandshakeLimitUs = 3000 * 1000; // a connection must say hello in this time
} // namespace

SlaveSession::SlaveSession(QObject *parent)
    : QObject(parent)
    , m_server(this)
    , m_udp(this)
    , m_watchdog(this)
{
    connect(&m_server, &QTcpServer::newConnection, this, &SlaveSession::onNewConnection);
    connect(&m_udp, &QUdpSocket::readyRead, this, &SlaveSession::onDatagrams);
    m_watchdog.setInterval(250);
    connect(&m_watchdog, &QTimer::timeout, this, &SlaveSession::onWatchdog);
}

SlaveSession::~SlaveSession() = default;

void SlaveSession::listen(quint16 port, const SecretKey &key, const QSize &screen, quint16 bulkPort)
{
    stop();
    m_key = key;
    m_screen = screen;
    m_bulkPort = bulkPort;
    if (!m_server.listen(QHostAddress::AnyIPv4, port)) {
        emit listeningChanged(false, m_server.errorString());
        return;
    }
    // The mouse channel uses the same port number over UDP.
    if (!m_udp.bind(QHostAddress::AnyIPv4, m_server.serverPort(), QAbstractSocket::DontShareAddress)) {
        const QString error = m_udp.errorString();
        m_server.close();
        emit listeningChanged(false, error);
        return;
    }
    m_watchdog.start();
    emit listeningChanged(true, QString());
}

void SlaveSession::stop()
{
    m_watchdog.stop();
    m_server.close();
    m_udp.close();
    while (!m_peers.isEmpty())
        closePeer(m_peers.first().link);
}

quint16 SlaveSession::port() const
{
    return m_server.serverPort();
}

void SlaveSession::setScreen(const QSize &screen)
{
    m_screen = screen;
    if (m_master)
        m_master->send(Screen{ screen.width(), screen.height() });
}

void SlaveSession::onNewConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        auto *link = new Link(socket, false, m_key);
        link->setParent(this);
        Peer peer;
        peer.link = link;
        peer.connectedAt = nowUs();
        m_peers.append(peer);
        connect(link, &Link::ready, this, [this, link] { onLinkReady(link); });
        connect(link, &Link::received, this, [this, link](const Message &message) { onMessage(link, message); });
        connect(link, &Link::failed, this, [this, link] { closePeer(link); });
        link->start();
    }
}

void SlaveSession::onLinkReady(Link *link)
{
    if (link->channel() == Channel::Video) {
        // Hand the link over once the socket's own code is off the call stack; until then it
        // buffers what arrives.
        link->pause();
        QMetaObject::invokeMethod(this, [this, link] {
            Peer *entry = peer(link);
            if (!entry)
                return; // failed in the meantime
            if (!m_videoThread || !m_master)
                return closePeer(link);
            m_peers.removeAt(int(entry - m_peers.constData()));
            link->disconnect(this);
            link->setParent(nullptr);
            link->moveToThread(m_videoThread);
            emit videoLinkReady(link);
        }, Qt::QueuedConnection);
        return;
    }
    if (link->channel() != Channel::Control)
        return closePeer(link);

    Peer *entry = peer(link);
    entry->opener.setKey(link->udpReceiveKey());
    entry->sealer.setKey(link->udpSendKey());
    link->send(Hello{ Role::Slave, QSysInfo::machineHostName(), m_screen.width(), m_screen.height(), m_bulkPort });
}

void SlaveSession::onMessage(Link *link, const Message &message)
{
    Peer *entry = peer(link);
    if (!entry)
        return;

    if (const Hello *hello = std::get_if<Hello>(&message)) {
        if (entry->greeted)
            return;
        if (hello->role == Role::Master) {
            // A newly connected master replaces the previous one.
            if (m_master)
                closePeer(m_master);
            peer(link)->greeted = true;
            m_master = link;
            m_lastHeard = nowUs();
            emit masterChanged(true, link->peerAddress().toString());
        } else if (hello->role == Role::Probe) {
            entry->greeted = true;
        } else {
            closePeer(link);
        }
        return;
    }
    if (!entry->greeted)
        return closePeer(link);

    if (const Ping *ping = std::get_if<Ping>(&message)) {
        const bool master = link == m_master;
        const quint32 lost = quint32(qMin<quint64>(entry->opener.lost(), 0xffffffffu));
        link->send(Pong{ ping->time, lost, master ? m_worstDelayUs : 0 });
        if (master) {
            m_worstDelayUs = 0;
            m_lastHeard = nowUs();
        }
        return;
    }
    if (link == m_master) {
        m_lastHeard = nowUs();
        onInput(message);
    }
}

// Mouse events on TCP carry the sequence number of the newest UDP move at that moment;
// moves up to it are stale once the event has been applied.
void SlaveSession::onInput(const Message &message)
{
    MouseOpener &opener = peer(m_master)->opener;
    if (const Enter *e = std::get_if<Enter>(&message)) {
        m_entered = true;
        opener.advanceTo(e->seq);
        emit enter(e->x, e->y);
    } else if (std::holds_alternative<Leave>(message)) {
        m_entered = false;
        emit leave();
    } else if (!m_entered) {
        return;
    } else if (const MouseButton *b = std::get_if<MouseButton>(&message)) {
        opener.advanceTo(b->seq);
        emit button(b->button, b->down, b->x, b->y);
    } else if (const MouseWheel *w = std::get_if<MouseWheel>(&message)) {
        opener.advanceTo(w->seq);
        emit wheel(w->delta, w->horizontal, w->x, w->y);
    } else if (const Key *k = std::get_if<Key>(&message)) {
        emit key(k->scan, k->vk, k->down, k->extended);
    }
}

void SlaveSession::onDatagrams()
{
    while (m_udp.hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_udp.receiveDatagram();
        const QByteArray data = datagram.data();
        MousePacket packet;
        // Whichever connection's key opens the datagram is the one it belongs to.
        for (Peer &entry : m_peers) {
            if (!entry.greeted || !entry.opener.open(data, packet))
                continue;
            if (packet.type == MousePacket::Probe) {
                m_udp.writeDatagram(entry.sealer.seal({ MousePacket::Echo, 0, 0, packet.sendTimeUs }),
                                    datagram.senderAddress(), quint16(datagram.senderPort()));
            } else if (packet.type == MousePacket::Move && entry.link == m_master && m_entered) {
                const quint64 now = nowUs();
                if (m_previousSent != 0) {
                    const qint64 delay = qint64(now - m_previousArrived) - qint64(packet.sendTimeUs - m_previousSent);
                    if (delay > qint64(m_worstDelayUs))
                        m_worstDelayUs = quint32(qMin<qint64>(delay, 10 * 1000 * 1000));
                }
                m_previousSent = packet.sendTimeUs;
                m_previousArrived = now;
                emit move(packet.x, packet.y);
            }
            break;
        }
    }
}

void SlaveSession::onWatchdog()
{
    const quint64 now = nowUs();
    if (m_master && now - m_lastHeard > kSilenceLimitUs)
        closePeer(m_master);
    for (int i = int(m_peers.size()) - 1; i >= 0; --i) {
        if (!m_peers[i].greeted && now - m_peers[i].connectedAt > kHandshakeLimitUs)
            closePeer(m_peers[i].link);
    }
}

void SlaveSession::closePeer(Link *link)
{
    if (Peer *entry = peer(link))
        m_peers.removeAt(int(entry - m_peers.constData()));
    if (link == m_master)
        dropMaster();
    link->disconnect(this);
    link->close();
    link->deleteLater();
}

// The master is gone: let go of everything it was holding down.
void SlaveSession::dropMaster()
{
    m_master = nullptr;
    m_entered = false;
    m_previousSent = 0;
    emit leave();
    emit masterChanged(false, QString());
}

SlaveSession::Peer *SlaveSession::peer(Link *link)
{
    for (Peer &entry : m_peers) {
        if (entry.link == link)
            return &entry;
    }
    return nullptr;
}

} // namespace floofy
