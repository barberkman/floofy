#include "Link.h"

#include <QTcpSocket>

namespace floofy {

namespace {
// Preface, sent in the clear by both sides: magic, protocol version, channel, public key.
const QByteArray kMagic = QByteArrayLiteral("FLFY");
constexpr int kPrefaceSize = 4 + 1 + 1 + SecureChannel::kPublicKeySize;
} // namespace

Link::Link(QTcpSocket *socket, bool client, const SecretKey &key, Channel channel)
    : m_socket(socket)
    , m_client(client)
    , m_channel(channel)
    , m_secure(client, key)
{
    m_socket->setParent(this);
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1); // no Nagle: send at once
    connect(m_socket, &QTcpSocket::readyRead, this, &Link::onReadyRead);
    connect(m_socket, &QTcpSocket::bytesWritten, this, &Link::bytesWritten);
    connect(m_socket, &QTcpSocket::disconnected, this, [this] { fail(Disconnected); });
    connect(m_socket, &QTcpSocket::errorOccurred, this, [this] { fail(Disconnected); });
}

void Link::start()
{
    QByteArray preface = kMagic;
    preface += char(kProtocolVersion);
    preface += char(m_client ? quint8(m_channel) : 0);
    preface += m_secure.publicKey();
    m_socket->write(preface);
    m_state = AwaitPreface;
    onReadyRead();
}

void Link::send(const Message &message)
{
    if (m_state != Ready)
        return;
    m_socket->write(FrameReader::frame(m_secure.encrypt(encode(message))));
    m_socket->flush();
}

void Link::close()
{
    if (m_state == Closed)
        return;
    m_state = Closed;
    m_socket->abort();
}

void Link::waitForClose(int timeoutMs)
{
    if (m_state != Ready)
        return;
    m_paused = true;
    m_socket->waitForDisconnected(timeoutMs);
}

qint64 Link::bytesToWrite() const
{
    return m_socket->bytesToWrite();
}

QHostAddress Link::peerAddress() const
{
    return m_socket->peerAddress();
}

void Link::resume()
{
    m_paused = false;
    onReadyRead();
}

void Link::onReadyRead()
{
    if (m_state == Idle || m_state == Closed)
        return;
    const QByteArray bytes = m_socket->readAll();
    if (m_state == Ready)
        m_frames.append(bytes);
    else
        m_handshake += bytes;
    process();
}

void Link::process()
{
    if (m_state == AwaitPreface) {
        if (m_handshake.size() < kPrefaceSize)
            return;
        if (!m_handshake.startsWith(kMagic))
            return fail(ProtocolError);
        if (quint8(m_handshake[4]) != kProtocolVersion)
            return fail(quint8(m_handshake[4]) < kProtocolVersion ? PeerOlder : PeerNewer);
        if (!m_client)
            m_channel = Channel(quint8(m_handshake[5]));
        if (!m_secure.setPeerPublicKey(m_handshake.mid(6, SecureChannel::kPublicKeySize)))
            return fail(ProtocolError);
        m_handshake.remove(0, kPrefaceSize);
        m_socket->write(m_secure.startSending());
        m_state = AwaitHeader;
    }

    if (m_state == AwaitHeader) {
        if (m_handshake.size() < SecureChannel::kHeaderSize)
            return;
        if (!m_secure.startReceiving(m_handshake.left(SecureChannel::kHeaderSize)))
            return fail(ProtocolError);
        m_frames.append(m_handshake.mid(SecureChannel::kHeaderSize));
        m_handshake.clear();
        m_state = Ready;
        emit ready();
    }

    while (m_state == Ready && !m_paused) {
        const std::optional<QByteArray> frame = m_frames.next();
        if (!frame) {
            if (m_frames.failed())
                fail(ProtocolError);
            return;
        }
        QByteArray plain;
        if (!m_secure.decrypt(*frame, plain)) {
            // With different passphrases the very first message is unreadable.
            return fail(m_decryptedAny ? ProtocolError : KeyMismatch);
        }
        m_decryptedAny = true;
        const std::optional<Message> message = decode(plain);
        if (!message)
            return fail(ProtocolError);
        emit received(*message);
    }
}

void Link::fail(Error error)
{
    if (m_state == Closed)
        return;
    m_state = Closed;
    if (error == KeyMismatch || error == PeerOlder || error == PeerNewer) {
        // Close politely, so what we already sent still arrives and the peer can see the
        // mismatch for itself instead of a bare connection reset.
        m_socket->disconnectFromHost();
    } else {
        m_socket->abort();
    }
    emit failed(error);
}

} // namespace floofy
