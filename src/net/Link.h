#pragma once

#include "core/Protocol.h"
#include "core/SecureChannel.h"

#include <QHostAddress>
#include <QObject>

class QTcpSocket;

namespace floofy {

// One encrypted TCP connection: handshake, then whole messages in both directions.
// Lives on the thread of whoever uses it; signals are meant for direct connections.
class Link : public QObject
{
    Q_OBJECT

public:
    // PeerOlder, PeerNewer: than this program, in the version of the protocol.
    enum Error { Disconnected, KeyMismatch, PeerOlder, PeerNewer, ProtocolError };

    // Takes over the socket. client: this side opened the connection and says which channel
    // it is; the accepting side learns the channel during the handshake.
    Link(QTcpSocket *socket, bool client, const SecretKey &key, Channel channel = Channel::Control);

    // Starts the handshake. A client calls this once the socket is connected.
    void start();
    void send(const Message &message);
    void close();
    // Blocks until the other side has closed the connection, or for that long, without passing on
    // what still arrives. For a last message: after close() it might not get there.
    void waitForClose(int timeoutMs);

    bool isReady() const { return m_state == Ready; }
    Channel channel() const { return m_channel; }
    qint64 bytesToWrite() const;
    QHostAddress peerAddress() const;
    SecretKey udpSendKey() const { return m_secure.udpSendKey(); }
    SecretKey udpReceiveKey() const { return m_secure.udpReceiveKey(); }

    // For handing the link to another thread: pause() in ready(), moveToThread(), then
    // resume() on the new thread once its signals are connected. Nothing is lost in between.
    void pause() { m_paused = true; }
    void resume();

signals:
    void ready(); // handshake done; messages can be sent
    void received(const floofy::Message &message);
    void failed(floofy::Link::Error error); // the link is closed after this
    void bytesWritten();

private:
    enum State { Idle, AwaitPreface, AwaitHeader, Ready, Closed };

    void onReadyRead();
    void process();
    void fail(Error error);

    QTcpSocket *m_socket;
    bool m_client;
    Channel m_channel;
    SecureChannel m_secure;
    State m_state = Idle;
    bool m_paused = false;
    bool m_decryptedAny = false;
    QByteArray m_handshake;
    FrameReader m_frames;
};

} // namespace floofy
