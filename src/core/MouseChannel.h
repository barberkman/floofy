#pragma once

#include "SecureChannel.h"

// The UDP side: mouse positions as sealed datagrams, `u64 seq | AEAD{type, x, y, sendTime}`.
// Positions are absolute, so a lost datagram is simply superseded by the next one.
namespace floofy {

struct MousePacket
{
    enum Type : quint8 { Move = 1, Probe = 2, Echo = 3 }; // Probe/Echo: is UDP getting through?

    quint8 type = Move;
    qint32 x = 0;
    qint32 y = 0;
    quint64 sendTimeUs = 0;
};

class MouseSealer
{
public:
    void setKey(const SecretKey &key); // a new session: the sequence restarts
    QByteArray seal(const MousePacket &packet);
    quint64 lastSeq() const { return m_seq; }

private:
    SecretKey m_key{};
    quint64 m_seq = 0;
};

class MouseOpener
{
public:
    void setKey(const SecretKey &key);
    // False when the datagram is not authentic or not newer than the last one accepted, which
    // drops late, duplicated and replayed datagrams.
    bool open(const QByteArray &datagram, MousePacket &packet);
    // A TCP event carried this sequence number; moves up to it are stale from now on.
    void advanceTo(quint64 seq);
    // Datagrams that never arrived, counted from gaps in the sequence.
    quint64 lost() const { return m_lost; }

private:
    SecretKey m_key{};
    quint64 m_lastSeq = 0;
    quint64 m_lost = 0;
};

} // namespace floofy
