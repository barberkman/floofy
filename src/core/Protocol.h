#pragma once

#include <QByteArray>
#include <QString>

#include <optional>
#include <variant>

// Messages sent over the two encrypted TCP connections (control and bulk).
namespace floofy {

constexpr quint8 kProtocolVersion = 1;
constexpr quint16 kDefaultPort = 47600;
// Largest frame accepted: a clipboard image at its cap plus overhead.
constexpr quint32 kMaxFrameSize = 40u * 1024 * 1024;
constexpr int kMaxClipboardSize = 32 * 1024 * 1024;

enum class Channel : quint8 { Control = 1, Bulk = 2 };

namespace Role {
enum : quint8 { Master = 1, Slave = 2, Probe = 3 }; // Probe: a master's Test button, sends no input
}
namespace Button {
enum : quint8 { Left = 1, Right = 2, Middle = 3, X1 = 4, X2 = 5 };
}
namespace ClipboardKind {
enum : quint8 { Text = 1, Png = 2 };
}

// Control channel -----------------------------------------------------------
struct Hello { quint8 role = 0; QString name; qint32 width = 0; qint32 height = 0; }; // size: slave's screen
struct Screen { qint32 width = 0; qint32 height = 0; };                              // slave's screen changed
struct Ping { quint64 time = 0; };
struct Pong { quint64 time = 0; quint32 lost = 0; quint32 worstDelayUs = 0; };
// Mouse events carry the position and the sequence number of the latest UDP move, so the
// slave can place them correctly relative to moves that arrive on the other channel.
struct Enter { qint32 x = 0; qint32 y = 0; quint64 seq = 0; };
struct Leave {};
struct MouseButton { quint8 button = 0; bool down = false; qint32 x = 0; qint32 y = 0; quint64 seq = 0; };
struct MouseWheel { qint16 delta = 0; bool horizontal = false; qint32 x = 0; qint32 y = 0; quint64 seq = 0; };
struct Key { quint16 scan = 0; quint16 vk = 0; bool down = false; bool extended = false; };

// Bulk channel --------------------------------------------------------------
struct Clipboard { quint8 kind = 0; QByteArray data; };
struct FileBegin { quint32 id = 0; quint64 size = 0; QString name; };
struct FileChunk { quint32 id = 0; QByteArray data; };
struct FileEnd { quint32 id = 0; };
struct FileCancel { quint32 id = 0; };
struct FileResult { quint32 id = 0; bool ok = false; };

using Message = std::variant<Hello, Screen, Ping, Pong, Enter, Leave, MouseButton, MouseWheel, Key,
                             Clipboard, FileBegin, FileChunk, FileEnd, FileCancel, FileResult>;

QByteArray encode(const Message &message);
// nullopt for an unknown type, a short message or trailing bytes.
std::optional<Message> decode(const QByteArray &bytes);

// Splits a TCP byte stream into frames: u32 little-endian length, then that many bytes.
class FrameReader
{
public:
    static QByteArray frame(const QByteArray &payload);

    void append(const QByteArray &bytes) { m_buffer += bytes; }
    // The next complete frame, or nullopt while more bytes are needed.
    std::optional<QByteArray> next();
    // True once a frame longer than kMaxFrameSize was announced; the stream is unusable then.
    bool failed() const { return m_failed; }

private:
    QByteArray m_buffer;
    bool m_failed = false;
};

} // namespace floofy
