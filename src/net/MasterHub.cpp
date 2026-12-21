#include "MasterHub.h"

#include "core/Clock.h"

#include <QNetworkDatagram>

namespace floofy {

MasterHub::MasterHub(OutQueue *queue, QObject *parent)
    : QObject(parent)
    , m_queue(queue)
    , m_udp(this)
    , m_tailTimer(this)
{
    // The socket binds itself on the first send, which happens on the network thread.
    connect(&m_udp, &QUdpSocket::readyRead, this, &MasterHub::onDatagrams);

    // Runs only while a re-send of a last mouse position is pending.
    m_tailTimer.setInterval(10);
    m_tailTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_tailTimer, &QTimer::timeout, this, &MasterHub::onTailTimer);
}

void MasterHub::setSlaves(const QList<SlaveConfig> &slaves)
{
    QHash<int, SlaveConfig> wanted;
    for (const SlaveConfig &config : slaves)
        wanted.insert(config.id, config);

    // Sessions whose slave is gone or whose settings changed start over.
    const QList<int> existing = m_sessions.keys();
    for (int id : existing) {
        const auto it = wanted.constFind(id);
        if (it == wanted.cend() || !(*it == m_sessions[id]->config()))
            remove(id);
    }
    for (const SlaveConfig &config : slaves) {
        if (m_sessions.contains(config.id))
            continue;
        auto *session = new MasterSession(config, &m_udp, false, this);
        connect(session, &MasterSession::statusChanged, this, &MasterHub::statusChanged);
        connect(session, &MasterSession::connectedChanged, this, &MasterHub::connectedChanged);
        m_sessions.insert(config.id, session);
        session->start();
    }
}

void MasterHub::remove(int id)
{
    MasterSession *session = m_sessions.take(id);
    const bool wasConnected = session->isConnected();
    session->disconnect(this);
    delete session;
    if (wasConnected)
        emit connectedChanged(id, false);
    emit statusChanged(id, SlaveStatus());
}

void MasterHub::flush()
{
    bool moved = false;
    for (const OutEvent &event : m_queue->drain()) {
        if (MasterSession *session = m_sessions.value(event.target)) {
            session->send(event);
            moved = moved || event.type == OutEvent::Move;
        }
    }
    if (moved && !m_tailTimer.isActive())
        m_tailTimer.start();
}

void MasterHub::onTailTimer()
{
    const quint64 now = nowUs();
    bool pending = false;
    for (MasterSession *session : std::as_const(m_sessions))
        pending = session->sendTail(now) || pending;
    if (!pending)
        m_tailTimer.stop();
}

void MasterHub::test(int requestId, const SlaveConfig &config)
{
    auto *session = new MasterSession(config, &m_udp, true, this);
    m_tests.append(session);
    connect(session, &MasterSession::testFinished, this, [this, session, requestId](const TestResult &result) {
        m_tests.removeOne(session);
        session->deleteLater();
        emit testFinished(requestId, result);
    });
    session->start();
}

// Only probe echoes come back on the mouse channel; the session whose key opens one takes it.
void MasterHub::onDatagrams()
{
    while (m_udp.hasPendingDatagrams()) {
        const QByteArray datagram = m_udp.receiveDatagram().data();
        bool taken = false;
        for (MasterSession *session : std::as_const(m_sessions)) {
            if ((taken = session->handleDatagram(datagram)))
                break;
        }
        for (int i = 0; !taken && i < m_tests.size(); ++i)
            taken = m_tests[i]->handleDatagram(datagram);
    }
}

} // namespace floofy
