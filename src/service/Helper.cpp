#include "Helper.h"

#include "platform/win/Screens.h"
#include "platform/win/ServiceNames.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>

using floofy::SlaveSession;

namespace {
constexpr int kPollMs = 1000;
constexpr int kMaxCommand = 256; // the commands are short; anything longer gets no memory here
}

Helper::Helper(const ServiceConfig &config, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_session(this)
    , m_share(&m_session)
    , m_poll(this)
    , m_server(this)
{
    connect(&m_session, &SlaveSession::enter, this, [this](int x, int y) {
        m_injector.post([=](InputInjector &injector) { injector.enter(x, y); });
    });
    connect(&m_session, &SlaveSession::move, this, [this](int x, int y) {
        m_injector.post([=](InputInjector &injector) { injector.move(x, y); }, true);
    });
    connect(&m_session, &SlaveSession::button, this, [this](int button, bool down, int x, int y) {
        m_injector.post([=](InputInjector &injector) { injector.button(button, down, x, y); });
    });
    connect(&m_session, &SlaveSession::wheel, this, [this](int delta, bool horizontal, int x, int y) {
        m_injector.post([=](InputInjector &injector) { injector.wheel(delta, horizontal, x, y); });
    });
    connect(&m_session, &SlaveSession::key, this, [this](int scan, int vk, bool down, bool extended) {
        m_injector.post([=](InputInjector &injector) { injector.key(scan, vk, down, extended); });
    });
    connect(&m_session, &SlaveSession::leave, this, [this] {
        m_injector.post([](InputInjector &injector) { injector.leave(); });
    });
    connect(&m_session, &SlaveSession::listeningChanged, this, [this](bool listening, const QString &error) {
        m_listening = listening;
        m_error = error;
        report();
    });
    connect(&m_session, &SlaveSession::masterChanged, this, [this](bool connected, const QString &address) {
        m_master = connected ? address : QString();
        report();
    });
    connect(&m_share, &ScreenShare::viewingChanged, this, [this](bool viewing) {
        m_viewing = viewing;
        report();
    });

    // There is no window here that Windows would tell about a changed display. The same timer
    // tries again when the port was still taken, by a Floofy that is just letting go of it.
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        const QSize screen = Screens::desktop().size();
        if (screen != m_screen) {
            m_screen = screen;
            m_session.setScreen(screen);
        }
        if (!m_paused && !m_listening)
            listen();
    });
    m_poll.start();

    m_server.setSocketOptions(QLocalServer::WorldAccessOption); // Floofy runs as the user
    connect(&m_server, &QLocalServer::newConnection, this, &Helper::onFloofyConnected);
    m_server.listen(ServiceNames::kSocket);
    listen();
}

void Helper::listen()
{
    m_screen = Screens::desktop().size();
    m_session.listen(m_config.port, m_config.key, m_screen, quint16(m_config.port + floofy::kBulkPortOffset));
}

void Helper::onFloofyConnected()
{
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        m_clients.append(socket);
        socket->setReadBufferSize(kMaxCommand);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { onCommands(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
            m_clients.removeOne(socket);
            socket->deleteLater();
        });
        socket->write(status());
        onCommands(socket);
    }
}

void Helper::onCommands(QLocalSocket *socket)
{
    while (socket->canReadLine()) {
        const QByteArray command = socket->readLine().trimmed();
        if (command == ServiceNames::kPause)
            setPaused(true);
        else if (command == ServiceNames::kResume)
            setPaused(false);
    }
    if (socket->bytesAvailable() >= kMaxCommand)
        socket->abort(); // not Floofy
}

void Helper::setPaused(bool paused)
{
    if (paused == m_paused)
        return;
    m_paused = paused;
    if (paused) {
        m_session.stop();
        m_listening = false;
        m_error.clear();
        report();
    } else {
        listen();
    }
}

void Helper::report()
{
    const QByteArray line = status();
    for (QLocalSocket *socket : std::as_const(m_clients))
        socket->write(line);
}

QByteArray Helper::status() const
{
    return QJsonDocument(QJsonObject{ { "listening", m_listening }, { "error", m_error }, { "master", m_master },
                                      { "viewing", m_viewing } })
               .toJson(QJsonDocument::Compact) + '\n';
}
