#include "Protocol.h"

#include <QDataStream>
#include <QIODevice>
#include <QtEndian>

#include <utility>

namespace floofy {

namespace {

template <class A> void io(A &a, SyncEntry &m);
template <class A> void io(A &a, SyncPair &m);

// One field list per message serves both directions: `a & field` writes or reads.
struct Writer
{
    QDataStream &s;
    template <class T> Writer &operator&(T &v) { s << v; return *this; }
    Writer &operator&(QString &v) { s << v.toUtf8(); return *this; }
    Writer &operator&(SyncEntry &v) { io(*this, v); return *this; }
    Writer &operator&(SyncPair &v) { io(*this, v); return *this; }
    template <class T> Writer &operator&(QList<T> &list)
    {
        s << quint32(list.size());
        for (T &item : list)
            *this & item;
        return *this;
    }
};

struct Reader
{
    QDataStream &s;
    template <class T> Reader &operator&(T &v) { s >> v; return *this; }
    Reader &operator&(QString &v)
    {
        QByteArray utf8;
        s >> utf8;
        v = QString::fromUtf8(utf8);
        return *this;
    }
    Reader &operator&(SyncEntry &v) { io(*this, v); return *this; }
    Reader &operator&(SyncPair &v) { io(*this, v); return *this; }
    // Stops at the first item that is not there, so a count that lies cannot fill the memory.
    template <class T> Reader &operator&(QList<T> &list)
    {
        quint32 count = 0;
        s >> count;
        list.clear();
        for (quint32 i = 0; i < count && s.status() == QDataStream::Ok; ++i) {
            T item;
            *this & item;
            list.append(item);
        }
        return *this;
    }
};

template <class A> void io(A &a, Hello &m) { a & m.role & m.name & m.width & m.height & m.bulkPort; }
template <class A> void io(A &a, Screen &m) { a & m.width & m.height; }
template <class A> void io(A &a, Ping &m) { a & m.time; }
template <class A> void io(A &a, Pong &m) { a & m.time & m.lost & m.worstDelayUs; }
template <class A> void io(A &a, Enter &m) { a & m.x & m.y & m.seq; }
template <class A> void io(A &, Leave &) {}
template <class A> void io(A &a, MouseButton &m) { a & m.button & m.down & m.x & m.y & m.seq; }
template <class A> void io(A &a, MouseWheel &m) { a & m.delta & m.horizontal & m.x & m.y & m.seq; }
template <class A> void io(A &a, Key &m) { a & m.scan & m.vk & m.down & m.extended; }
template <class A> void io(A &a, Clipboard &m) { a & m.kind & m.data; }
template <class A> void io(A &a, FileBegin &m) { a & m.id & m.size & m.name & m.pair & m.mtime; }
template <class A> void io(A &a, FileChunk &m) { a & m.id & m.data; }
template <class A> void io(A &a, FileEnd &m) { a & m.id; }
template <class A> void io(A &a, FileCancel &m) { a & m.id; }
template <class A> void io(A &a, FileResult &m) { a & m.id & m.ok; }
template <class A> void io(A &a, SyncEntry &m) { a & m.path & m.size & m.mtime; }
template <class A> void io(A &a, SyncPair &m) { a & m.id & m.name & m.toSlave & m.automatic & m.synced & m.folder & m.deleteExtras; }
template <class A> void io(A &a, SyncPairs &m) { a & m.pairs; }
template <class A> void io(A &a, SyncStart &m) { a & m.id & m.flags; }
template <class A> void io(A &a, SyncList &m) { a & m.id & m.flags & m.entries & m.unreadable & m.destination; }
template <class A> void io(A &a, SyncNeed &m) { a & m.id & m.held & m.replaces & m.deletes & m.paths; }
template <class A> void io(A &a, SyncEnd &m) { a & m.id; }
template <class A> void io(A &a, SyncDone &m) { a & m.id & m.copied & m.deleted & m.failed & m.error; }
template <class A> void io(A &a, FrameRequest &m) { a & m.keyFrame; }
template <class A> void io(A &a, VideoFrame &m) { a & m.keyFrame & m.ageUs & m.data; }
template <class A> void io(A &a, ScreenState &m) { a & m.status & m.x & m.y & m.width & m.height & m.display; }
template <class A> void io(A &a, CursorShape &m) { a & m.visible & m.hotX & m.hotY & m.png; }
template <class A> void io(A &a, ViewRequest &m) { a & m.mode & m.width & m.height & m.scale & m.refresh; }

void setUp(QDataStream &s)
{
    s.setByteOrder(QDataStream::LittleEndian);
    s.setVersion(QDataStream::Qt_6_5); // fixes the QByteArray length format
}

template <class T> std::optional<Message> readAs(QDataStream &s)
{
    T message;
    Reader reader{ s };
    io(reader, message);
    if (s.status() != QDataStream::Ok || !s.atEnd())
        return std::nullopt;
    return Message(std::move(message));
}

template <std::size_t... I>
std::optional<Message> readIndex(std::size_t index, QDataStream &s, std::index_sequence<I...>)
{
    std::optional<Message> result;
    ((index == I ? void(result = readAs<std::variant_alternative_t<I, Message>>(s)) : void()), ...);
    return result;
}

} // namespace

// The type byte is the variant index + 1, so 0 is never valid.
QByteArray encode(const Message &message)
{
    QByteArray bytes;
    QDataStream s(&bytes, QIODevice::WriteOnly);
    setUp(s);
    s << quint8(message.index() + 1);
    Message copy = message; // io() takes non-const fields; byte arrays are shared, not copied
    std::visit([&s](auto &m) {
        Writer writer{ s };
        io(writer, m);
    }, copy);
    return bytes;
}

std::optional<Message> decode(const QByteArray &bytes)
{
    QDataStream s(bytes);
    setUp(s);
    quint8 type = 0;
    s >> type;
    if (s.status() != QDataStream::Ok || type == 0 || type > std::variant_size_v<Message>)
        return std::nullopt;
    return readIndex(type - 1, s, std::make_index_sequence<std::variant_size_v<Message>>());
}

QByteArray FrameReader::frame(const QByteArray &payload)
{
    QByteArray framed(4, Qt::Uninitialized);
    qToLittleEndian<quint32>(quint32(payload.size()), framed.data());
    framed += payload;
    return framed;
}

std::optional<QByteArray> FrameReader::next()
{
    if (m_failed || m_buffer.size() < 4)
        return std::nullopt;
    const quint32 length = qFromLittleEndian<quint32>(m_buffer.constData());
    if (length > kMaxFrameSize) {
        m_failed = true;
        return std::nullopt;
    }
    if (quint32(m_buffer.size() - 4) < length)
        return std::nullopt;
    QByteArray payload = m_buffer.mid(4, length);
    m_buffer.remove(0, 4 + length);
    return payload;
}

} // namespace floofy
