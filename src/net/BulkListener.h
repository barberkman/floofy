#pragma once

#include "Link.h"

#include <QList>
#include <QTcpServer>

namespace floofy {

// The slave's side of the bulk connection (clipboard and files): listens on a port of its own,
// so it can run in another process than the SlaveSession, which takes the master's input. Lives
// on the bulk thread.
class BulkListener : public QObject
{
    Q_OBJECT

public:
    explicit BulkListener(QObject *parent = nullptr);
    ~BulkListener() override;

    // The port actually listened on (useful when listen() was given port 0).
    quint16 port() const { return m_server.serverPort(); }

public slots:
    void listen(quint16 port, const floofy::SecretKey &bulkKey);
    void stop();

signals:
    void listeningChanged(bool listening, const QString &error);
    // The master's bulk connection finished its handshake. The receiver owns the link, connects
    // to it and calls resume().
    void linkReady(floofy::Link *link);

private:
    void onNewConnection();
    void drop(Link *link);

    QTcpServer m_server;
    SecretKey m_key{};
    QList<Link *> m_pending; // still in the handshake
};

} // namespace floofy
