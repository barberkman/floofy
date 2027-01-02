#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>
#include <variant>

// Messages sent over the encrypted TCP connections (control, bulk and video).
namespace floofy {

constexpr quint8 kProtocolVersion = 6;
constexpr quint16 kDefaultPort = 47600;
// A slave listens for the bulk connection on the port after its own: another process may do that.
constexpr quint16 kBulkPortOffset = 1;
// Largest frame accepted: a clipboard image at its cap plus overhead.
constexpr quint32 kMaxFrameSize = 40u * 1024 * 1024;
constexpr int kMaxClipboardSize = 32 * 1024 * 1024;

enum class Channel : quint8 { Control = 1, Bulk = 2, Video = 3 };

namespace Role {
enum : quint8 { Master = 1, Slave = 2, Probe = 3 }; // Probe: a master's Test button, sends no input
}
namespace Button {
enum : quint8 { Left = 1, Right = 2, Middle = 3, X1 = 4, X2 = 5 };
}
namespace ClipboardKind {
enum : quint8 { Text = 1, Png = 2 };
}
namespace SyncFlag {
// Delete: also remove what the source does not have; only the master sets it. Confirmed: files
// may be replaced and deleted without asking.
enum : quint8 { Delete = 1, Confirmed = 2 };
}
namespace ScreenStatus {
// Protected: a UAC prompt or the lock screen, which a slave on Windows cannot show without the service.
// A Mac can show its lock screen, and says this only when it fails to.
enum : quint8 { Showing = 1, Protected = 2, NoDisplay = 3, Failed = 4 };
}
namespace ViewMode {
// What the slave's desktop looks like while the master looks at it. FitAlone: as large as the
// master's page, on a virtual display, with the slave's own monitors off. FitBeside: the same, but
// they stay on beside it. OwnScreen: as it is. Closed: the user has closed the view, so the slave
// puts everything back at once instead of waiting whether the master returns.
enum : quint8 { FitAlone = 0, FitBeside = 1, OwnScreen = 2, Closed = 3 };
}
namespace DisplayStatus {
// The slave's virtual display. Unknown: it has not looked yet.
enum : quint8 { Unknown = 0, NotInstalled = 1, Off = 2, On = 3, Failed = 4 };
}

// Control channel -----------------------------------------------------------
// size: slave's screen; bulkPort: where the slave listens for the bulk connection
struct Hello { quint8 role = 0; QString name; qint32 width = 0; qint32 height = 0; quint16 bulkPort = 0; };
struct Screen { qint32 width = 0; qint32 height = 0; }; // slave's screen changed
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
// pair: empty for a file the user sent. Otherwise the file belongs to a pass of that sync pair:
// name is its path relative to the pair's folder and mtime its modified time.
struct FileBegin { quint32 id = 0; quint64 size = 0; QString name; QString pair; qint64 mtime = 0; };
struct FileChunk { quint32 id = 0; QByteArray data; };
struct FileEnd { quint32 id = 0; };
struct FileCancel { quint32 id = 0; };
struct FileResult { quint32 id = 0; bool ok = false; };

// Folder sync, also on the bulk channel. A pair links a folder on the master to a folder on
// one slave; a pass copies what is missing or different from the source to the destination.
struct SyncEntry { QString path; quint64 size = 0; qint64 mtime = 0; }; // path relative to the folder, mtime in ms
struct SyncPair
{
    QString id;
    QString name;
    bool toSlave = true;    // the master's folder is the source
    bool automatic = false; // sync on connect and when the source changes
    bool synced = false;    // a pass has completed, so replacing files needs no confirmation
    QString folder;         // the sender's own folder, empty while not chosen
    bool deleteExtras = false; // files the source does not have go to the Recycle Bin

    bool operator==(const SyncPair &other) const
    {
        return id == other.id && name == other.name && toSlave == other.toSlave
            && automatic == other.automatic && synced == other.synced && folder == other.folder
            && deleteExtras == other.deleteExtras;
    }
};
// Each PC's view of the pairs. The master's decides everything but the slave's folder; from
// the slave's only the ids and folders are read.
struct SyncPairs { QList<SyncPair> pairs; };
struct SyncStart { QString id; quint8 flags = 0; };                           // to the source: run a pass
// The source's files. unreadable: folders it could not look into, so what they hold is not known.
// destination: the folder the list is meant for; if it has changed meanwhile, the flags are void.
struct SyncList { QString id; quint8 flags = 0; QList<SyncEntry> entries; QStringList unreadable; QString destination; };
// The destination's answer. held: the pass would replace and delete that many files and waits
// for the user's confirmation; nothing was changed.
struct SyncNeed { QString id; bool held = false; quint32 replaces = 0; quint32 deletes = 0; QStringList paths; };
struct SyncEnd { QString id; }; // the source sent everything that was needed
// The destination's result, or from either side with error set when it gives the pass up.
struct SyncDone { QString id; quint32 copied = 0; quint32 deleted = 0; quint32 failed = 0; QString error; };

// Video channel, open while the master looks at a slave's screen --------------
// Master: ready for one more frame. The slave sends none that was not asked for, so on a slow
// network there are fewer pictures instead of older ones. keyFrame: it must stand on its own.
struct FrameRequest { bool keyFrame = false; };
struct VideoFrame { bool keyFrame = false; quint32 ageUs = 0; QByteArray data; }; // H.264; age since the screen showed it
// The slave's main display, relative to its desktop's top-left; the size is 0 until it is known.
struct ScreenState { quint8 status = 0; qint32 x = 0; qint32 y = 0; qint32 width = 0; qint32 height = 0; quint8 display = 0; };
struct CursorShape { bool visible = false; qint32 hotX = 0; qint32 hotY = 0; QByteArray png; }; // png: empty while not known
// Master: how it wants to see the slave. The size is in pixels, scale in percent, refresh in Hz;
// only the Fit modes use them.
struct ViewRequest { quint8 mode = ViewMode::OwnScreen; qint32 width = 0; qint32 height = 0; quint16 scale = 100; quint16 refresh = 60; };

using Message = std::variant<Hello, Screen, Ping, Pong, Enter, Leave, MouseButton, MouseWheel, Key,
                             Clipboard, FileBegin, FileChunk, FileEnd, FileCancel, FileResult,
                             SyncPairs, SyncStart, SyncList, SyncNeed, SyncEnd, SyncDone,
                             FrameRequest, VideoFrame, ScreenState, CursorShape, ViewRequest>;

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
