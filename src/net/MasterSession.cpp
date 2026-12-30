#include "MasterSession.h"

#include "core/Clock.h"

#include <QSysInfo>
#include <QTcpSocket>
#include <QUdpSocket>

#include <algorithm>

namespace floofy {

namespace {

constexpr int kAttemptTimeoutMs = 3000;
constexpr int kRetryDelayMs = 1000;
constexpr int kPingIntervalMs = 250;
constexpr int kTestPingIntervalMs = 50; // a test pings faster to get a few samples quickly
constexpr int kTestPings = 4;
constexpr quint64 kSilenceLimitUs = 1000 * 1000; // no pong for this long: the connection is dead
constexpr quint64 kUdpFreshUs = 1500 * 1000;     // no echo for this long: UDP is not getting through
constexpr quint64 kTailDelayUs = 20 * 1000;
constexpr quint64 kTestWindowUs = 700 * 1000;    // how long a test waits for the first UDP echo
constexpr int kHistory = 40;                     // pongs in ten seconds

double pushAndMax(QList<double> &history, double value)
{
    history.append(value);
    if (history.size() > kHistory)
        history.removeFirst();
    return *std::max_element(history.cbegin(), history.cend());
}

} // namespace

MasterSession::MasterSession(const SlaveConfig &config, QUdpSocket *udp, bool probe, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_udp(udp)
    , m_probe(probe)
{
    m_attemptTimer.setSingleShot(true);
    m_retryTimer.setSingleShot(true);
    m_pingTimer.setInterval(probe ? kTestPingIntervalMs : kPingIntervalMs);
    connect(&m_attemptTimer, &QTimer::timeout, this, [this] { drop(ConnectError::NoAnswer); });
    connect(&m_retryTimer, &QTimer::timeout, this, &MasterSession::connectNow);
    connect(&m_pingTimer, &QTimer::timeout, this, &MasterSession::onPingTimer);
}

MasterSession::~MasterSession()
{
    if (m_link)
        m_link->close();
}

void MasterSession::start()
{
    connectNow();
}

void MasterSession::connectNow()
{
    m_status.state = SlaveStatus::Connecting;
    publish();

    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected, this, [this] {
        QTcpSocket *socket = m_socket;
        m_socket = nullptr;
        socket->disconnect(this); // the link takes over from here
        m_peer = socket->peerAddress();
        m_link = new Link(socket, true, m_config.key, Channel::Control);
        m_link->setParent(this);
        connect(m_link, &Link::ready, this, &MasterSession::onLinkReady);
        connect(m_link, &Link::received, this, &MasterSession::onMessage);
        connect(m_link, &Link::failed, this, [this](Link::Error error) {
            drop(error == Link::KeyMismatch ? ConnectError::KeyMismatch
                 : error == Link::PeerOlder ? ConnectError::SlaveOlder
                 : error == Link::PeerNewer ? ConnectError::SlaveNewer
                 : isConnected() ? ConnectError::Lost
                 : ConnectError::NoAnswer);
        });
        m_link->start();
    });
    connect(m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        drop(error == QAbstractSocket::ConnectionRefusedError ? ConnectError::Refused : ConnectError::NoAnswer);
    });
    m_socket->connectToHost(m_config.address, m_config.port);
    m_attemptTimer.start(kAttemptTimeoutMs);
}

void MasterSession::onLinkReady()
{
    m_link->send(Hello{ quint8(m_probe ? Role::Probe : Role::Master), QSysInfo::machineHostName(), 0, 0 });
}

void MasterSession::onMessage(const Message &message)
{
    if (const Hello *hello = std::get_if<Hello>(&message)) {
        if (isConnected())
            return;
        if (hello->role != Role::Slave)
            return drop(ConnectError::NoAnswer); // a master on that port, not a slave
        m_attemptTimer.stop();
        m_sealer.setKey(m_link->udpSendKey());
        m_opener.setKey(m_link->udpReceiveKey());
        m_status = SlaveStatus();
        m_status.state = SlaveStatus::Connected;
        m_status.name = hello->name;
        m_status.screen = QSize(hello->width, hello->height);
        m_status.bulkPort = hello->bulkPort;
        m_connectedAt = m_lastPong = nowUs();
        m_lastEcho = 0;
        m_rtts.clear();
        m_mouseDelays.clear();
        publish();
        emit connectedChanged(m_config.id, true);
        m_pingTimer.start();
        onPingTimer();
    } else if (!isConnected()) {
        return;
    } else if (const Screen *screen = std::get_if<Screen>(&message)) {
        m_status.screen = QSize(screen->width, screen->height);
        publish();
    } else if (const Pong *pong = std::get_if<Pong>(&message)) {
        const quint64 now = nowUs();
        m_lastPong = now;
        m_status.rttMs = (now - pong->time) / 1000.0;
        m_status.worstRttMs = pushAndMax(m_rtts, m_status.rttMs);
        m_status.lostPackets = pong->lost;
        m_status.worstMouseDelayMs = pushAndMax(m_mouseDelays, pong->worstDelayUs / 1000.0);
        m_status.udpOk = m_lastEcho != 0 && now - m_lastEcho < kUdpFreshUs;
        publish();
        if (m_probe && m_rtts.size() >= kTestPings && (m_status.udpOk || now - m_connectedAt > kTestWindowUs))
            finishTest();
    }
}

void MasterSession::onPingTimer()
{
    const quint64 now = nowUs();
    if (now - m_lastPong > kSilenceLimitUs)
        return drop(ConnectError::Lost);
    m_link->send(Ping{ now });
    // A probe on the mouse channel with every ping shows whether UDP gets through.
    m_udp->writeDatagram(m_sealer.seal({ MousePacket::Probe, 0, 0, now }), m_peer, m_config.port);
}

void MasterSession::send(const OutEvent &event)
{
    if (!isConnected())
        return;
    switch (event.type) {
    case OutEvent::Move:
        sendMove(event.x, event.y);
        m_tailPending = true;
        m_lastMoveAt = nowUs();
        m_lastX = event.x;
        m_lastY = event.y;
        break;
    case OutEvent::Enter:
        m_tailPending = false; // it would take the cursor back to where it was before
        m_link->send(Enter{ event.x, event.y, m_sealer.lastSeq() });
        break;
    case OutEvent::Leave:
        m_tailPending = false;
        m_link->send(Leave{});
        break;
    case OutEvent::Button:
        m_link->send(MouseButton{ event.button, event.down, event.x, event.y, m_sealer.lastSeq() });
        break;
    case OutEvent::Wheel:
        m_link->send(MouseWheel{ event.delta, event.horizontal, event.x, event.y, m_sealer.lastSeq() });
        break;
    case OutEvent::Key:
        m_link->send(Key{ event.scan, event.vk, event.down, event.extended });
        break;
    }
}

bool MasterSession::sendTail(quint64 now)
{
    if (!m_tailPending)
        return false;
    if (now - m_lastMoveAt < kTailDelayUs)
        return true;
    m_tailPending = false;
    if (isConnected())
        sendMove(m_lastX, m_lastY);
    return false;
}

bool MasterSession::handleDatagram(const QByteArray &datagram)
{
    MousePacket packet;
    if (!isConnected() || !m_opener.open(datagram, packet))
        return false;
    if (packet.type == MousePacket::Echo) {
        m_lastEcho = nowUs();
        if (!m_status.udpOk) {
            m_status.udpOk = true;
            publish();
        }
        if (m_probe && m_rtts.size() >= kTestPings)
            finishTest();
    }
    return true;
}

void MasterSession::sendMove(qint32 x, qint32 y)
{
    m_udp->writeDatagram(m_sealer.seal({ MousePacket::Move, x, y, nowUs() }), m_peer, m_config.port);
}

// The connection attempt failed or the connection died. A probe reports and stops; a real
// session tries again shortly.
void MasterSession::drop(ConnectError error)
{
    const bool wasConnected = isConnected();
    m_attemptTimer.stop();
    m_pingTimer.stop();
    m_tailPending = false;
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    if (m_link) {
        m_link->disconnect(this);
        m_link->close();
        m_link->deleteLater();
        m_link = nullptr;
    }
    m_status.state = m_probe ? SlaveStatus::Off : SlaveStatus::Connecting;
    m_status.error = error;
    m_status.udpOk = false;
    publish();
    if (wasConnected)
        emit connectedChanged(m_config.id, false);
    if (m_probe)
        emit testFinished(TestResult{ error, 0, false });
    else
        m_retryTimer.start(kRetryDelayMs);
}

void MasterSession::finishTest()
{
    // The first ping also pays for setting the connection up, so report the best one.
    const TestResult result{ ConnectError::None, *std::min_element(m_rtts.cbegin(), m_rtts.cend()), m_status.udpOk };
    m_pingTimer.stop();
    m_link->disconnect(this);
    m_link->close();
    m_status.state = SlaveStatus::Off;
    emit testFinished(result);
}

void MasterSession::publish()
{
    emit statusChanged(m_config.id, m_status);
}

} // namespace floofy
