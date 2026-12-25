#include "BulkListener.h"

#include <QTcpSocket>
#include <QTimer>

namespace floofy {

namespace {
constexpr int kHandshakeLimitMs = 3000;
} // namespace

BulkListener::BulkListener(QObject *parent)
    : QObject(parent)
    , m_server(this)
{
    connect(&m_server, &QTcpServer::newConnection, this, &BulkListener::onNewConnection);
}

BulkListener::~BulkListener() = default;

void BulkListener::listen(quint16 port, const SecretKey &bulkKey)
{
    stop();
    m_key = bulkKey;
    const bool ok = m_server.listen(QHostAddress::AnyIPv4, port);
    emit listeningChanged(ok, ok ? QString() : m_server.errorString());
}

void BulkListener::stop()
{
    m_server.close();
    while (!m_pending.isEmpty())
        drop(m_pending.first());
}

void BulkListener::onNewConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        auto *link = new Link(socket, false, m_key);
        link->setParent(this);
        m_pending.append(link);
        connect(link, &Link::failed, this, [this, link] { drop(link); });
        connect(link, &Link::ready, this, [this, link] {
            if (link->channel() != Channel::Bulk)
                return drop(link);
            m_pending.removeOne(link);
            link->disconnect(this);
            link->setParent(nullptr);
            link->pause(); // keeps what arrives until the receiver has connected to it
            emit linkReady(link);
        });
        QTimer::singleShot(kHandshakeLimitMs, link, [this, link] {
            if (m_pending.contains(link))
                drop(link);
        });
        link->start();
    }
}

void BulkListener::drop(Link *link)
{
    m_pending.removeOne(link);
    link->disconnect(this);
    link->close();
    link->deleteLater();
}

} // namespace floofy
