#include "ViewClient.h"

#include <QSysInfo>
#include <QTcpSocket>

namespace floofy {

namespace {
constexpr int kAttemptTimeoutMs = 3000;
constexpr int kRetryDelayMs = 1000;
// Frames on their way at once: one is being sent while the slave makes the next.
constexpr int kFramesInFlight = 2;
constexpr int kLeaveTimeoutMs = 300;
} // namespace

ViewClient::ViewClient(QObject *parent)
    : QObject(parent)
    , m_attemptTimer(this)
    , m_retryTimer(this)
{
    m_attemptTimer.setSingleShot(true);
    m_retryTimer.setSingleShot(true);
    connect(&m_attemptTimer, &QTimer::timeout, this, &ViewClient::linkLost);
    connect(&m_retryTimer, &QTimer::timeout, this, &ViewClient::connectNow);
}

ViewClient::~ViewClient()
{
    stop();
}

void ViewClient::connectTo(const QString &address, quint16 port, const SecretKey &key)
{
    stop();
    m_address = address;
    m_port = port;
    m_key = key;
    m_active = true;
    connectNow();
}

void ViewClient::stop()
{
    m_active = false; // no reconnecting from here on
    linkLost();
}

void ViewClient::leave()
{
    if (m_connected) {
        m_link->disconnect(this);
        m_link->send(ViewRequest{ ViewMode::Closed });
        m_link->waitForClose(kLeaveTimeoutMs);
    }
    stop();
}

void ViewClient::setView(const ViewRequest &view)
{
    m_view = view;
    if (m_connected)
        m_link->send(view);
}

void ViewClient::connectNow()
{
    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected, this, [this] {
        QTcpSocket *socket = m_socket;
        m_socket = nullptr;
        socket->disconnect(this);
        m_link = new Link(socket, true, m_key, Channel::Video);
        m_link->setParent(this);
        connect(m_link, &Link::ready, this,
                [this] { m_link->send(Hello{ Role::Master, QSysInfo::machineHostName() }); });
        connect(m_link, &Link::received, this, &ViewClient::onMessage);
        connect(m_link, &Link::failed, this, &ViewClient::linkLost);
        m_link->start();
    });
    connect(m_socket, &QTcpSocket::errorOccurred, this, &ViewClient::linkLost);
    m_socket->connectToHost(m_address, m_port);
    m_attemptTimer.start(kAttemptTimeoutMs);
}

void ViewClient::linkLost()
{
    const bool wasConnected = m_connected;
    m_connected = false;
    m_attemptTimer.stop();
    m_retryTimer.stop();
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
    if (wasConnected)
        emit connectedChanged(false);
    if (m_active)
        m_retryTimer.start(kRetryDelayMs);
}

void ViewClient::onMessage(const Message &message)
{
    if (std::holds_alternative<Hello>(message)) {
        if (m_connected)
            return;
        m_connected = true;
        m_attemptTimer.stop();
        m_owed = kFramesInFlight;
        m_keyFrame = true;
        emit connectedChanged(true);
        // Before the first picture is asked for: the slave can start changing its displays.
        if (m_view)
            m_link->send(*m_view);
        request();
    } else if (!m_connected) {
        return;
    } else if (const VideoFrame *video = std::get_if<VideoFrame>(&message)) {
        emit frame(*video);
    } else if (const ScreenState *state = std::get_if<ScreenState>(&message)) {
        emit stateChanged(*state);
    } else if (const CursorShape *cursor = std::get_if<CursorShape>(&message)) {
        emit cursorChanged(*cursor);
    }
}

void ViewClient::next(bool keyFrame)
{
    if (!m_connected)
        return;
    ++m_owed;
    m_keyFrame = m_keyFrame || keyFrame;
    request();
}

void ViewClient::setPaused(bool paused)
{
    m_paused = paused;
    request();
}

void ViewClient::request()
{
    if (!m_connected || m_paused)
        return;
    for (; m_owed > 0; --m_owed) {
        m_link->send(FrameRequest{ m_keyFrame });
        m_keyFrame = false;
    }
}

} // namespace floofy
