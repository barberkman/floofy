#include "MouseChannel.h"

#include <QtEndian>

#include <sodium.h>

#include <cstring>

namespace floofy {

namespace {

constexpr int kSeqSize = 8;
constexpr int kPlainSize = 1 + 4 + 4 + 8;
constexpr int kDatagramSize = kSeqSize + kPlainSize + crypto_aead_xchacha20poly1305_ietf_ABYTES;

// The sequence number is unique per key, so it serves as the nonce.
void makeNonce(const char *seqBytes, unsigned char nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES])
{
    std::memset(nonce, 0, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
    std::memcpy(nonce, seqBytes, kSeqSize);
}

} // namespace

void MouseSealer::setKey(const SecretKey &key)
{
    m_key = key;
    m_seq = 0;
}

QByteArray MouseSealer::seal(const MousePacket &packet)
{
    ++m_seq;

    unsigned char plain[kPlainSize];
    plain[0] = packet.type;
    qToLittleEndian<qint32>(packet.x, plain + 1);
    qToLittleEndian<qint32>(packet.y, plain + 5);
    qToLittleEndian<quint64>(packet.sendTimeUs, plain + 9);

    QByteArray datagram(kDatagramSize, Qt::Uninitialized);
    qToLittleEndian<quint64>(m_seq, datagram.data());
    unsigned char nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    makeNonce(datagram.constData(), nonce);
    crypto_aead_xchacha20poly1305_ietf_encrypt(
        reinterpret_cast<unsigned char *>(datagram.data()) + kSeqSize, nullptr, plain, kPlainSize,
        reinterpret_cast<const unsigned char *>(datagram.constData()), kSeqSize, nullptr, nonce, m_key.data());
    return datagram;
}

void MouseOpener::setKey(const SecretKey &key)
{
    m_key = key;
    m_lastSeq = 0;
    m_lost = 0;
}

bool MouseOpener::open(const QByteArray &datagram, MousePacket &packet)
{
    if (datagram.size() != kDatagramSize)
        return false;
    const quint64 seq = qFromLittleEndian<quint64>(datagram.constData());
    if (seq <= m_lastSeq)
        return false;

    unsigned char nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    makeNonce(datagram.constData(), nonce);
    unsigned char plain[kPlainSize];
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            plain, nullptr, nullptr,
            reinterpret_cast<const unsigned char *>(datagram.constData()) + kSeqSize, datagram.size() - kSeqSize,
            reinterpret_cast<const unsigned char *>(datagram.constData()), kSeqSize, nonce, m_key.data()) != 0)
        return false;

    m_lost += seq - m_lastSeq - 1;
    m_lastSeq = seq;
    packet.type = plain[0];
    packet.x = qFromLittleEndian<qint32>(plain + 1);
    packet.y = qFromLittleEndian<qint32>(plain + 5);
    packet.sendTimeUs = qFromLittleEndian<quint64>(plain + 9);
    return true;
}

void MouseOpener::advanceTo(quint64 seq)
{
    if (seq > m_lastSeq)
        m_lastSeq = seq;
}

} // namespace floofy
