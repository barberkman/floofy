#pragma once

#include "core/Protocol.h"

#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QSet>

#include <optional>

namespace floofy {

// A sync pair as this PC knows it: pair.folder is its own folder, peerId the PC on the other end.
struct SyncPairConfig
{
    SyncPair pair;
    int peerId = 0;
    QString remoteFolder; // master: the slave's folder as the app knows it, which pair.synced is about
};

// Where a pair's sync stands, for the Sync page.
struct SyncStatus
{
    enum State { Idle, Scanning, Held, Copying, Done, Failed };

    State state = Idle;
    int done = 0;     // Copying: files finished ...
    int total = 0;    // ... out of this many
    int replaces = 0; // Held: files the pass would overwrite on the destination ...
    int deletes = 0;  // ... and delete there
    int copied = 0;   // Done
    int deleted = 0;
    int skipped = 0;  // Done: files that could not be read, written or deleted
    QString error;    // Failed
    SyncPair pair;    // Done: the settings the pass ran with
};

// The folder sync with one PC: the pairs shared with it and their passes. A pass copies what
// is missing or different from the source folder to the destination folder, and for a pair with
// deleteExtras also moves what the source does not have to the Recycle Bin. The files themselves
// travel through the BulkPeer that owns this object; it lives on the bulk thread.
//
// Until a pass has completed between two folders, one that would replace or delete anything is
// held and asks first. Whether that is settled, and whether files are deleted, is up to the
// master's settings: a slave's copy of them can be a moment behind.
class FolderSync : public QObject
{
    Q_OBJECT

public:
    // Ids of the files a pass sends start here, far above the ids of the user's own transfers.
    static constexpr int kFirstFileId = 0x40000000;

    using QObject::QObject;

    // This PC is the master of the pairs; the other one is its slave.
    void setMaster(bool master) { m_master = master; }
    // The pairs shared with this PC, each with this PC's own folder. A pass whose pair is gone or
    // has other folders or settings now is given up; automatic pairs then start a new one.
    void setPairs(const QList<SyncPairConfig> &pairs);
    void setConnected(bool connected);
    // The Sync button, or a change in a watched folder. Works from either end of the pair.
    void start(const QString &pairId, quint8 flags);
    void onMessage(const Message &message);

    // A file of a pass is arriving: where it belongs, or empty when no pass asked for it.
    QString acceptFile(const QString &pairId, const QString &relativePath);
    void fileReceived(const QString &pairId, bool ok);
    void fileSent(int transferId, bool ok);

signals:
    void send(const floofy::Message &message);
    void sendFile(int transferId, const QString &path, const QString &pairId, const QString &relativePath);
    // A pass was given up: files of it that are still waiting or on their way are not wanted.
    void passStopped(const QString &pairId);
    // The other PC's view of the pairs: the definitions on a slave, the slave's folders on the master.
    void pairsReceived(const QList<floofy::SyncPair> &pairs);
    void statusChanged(const QString &pairId, const floofy::SyncStatus &status);

private:
    struct Pair
    {
        SyncPair config;
        QString remoteFolder; // see SyncPairConfig
        bool armed = false; // ready, automatic and this PC is the source: it syncs by itself

        // The running pass.
        bool running = false;
        int total = 0; // files to copy
        int done = 0;  // of those, finished one way or the other
        quint64 reportedAt = 0;
        // As the source:
        QSet<QString> listed;        // what was offered; nothing else is sent
        QSet<int> sending;           // files queued or on their way
        std::optional<quint8> again; // a pass was asked for meanwhile: run it afterwards, with these flags
        // As the destination:
        QSet<QString> expected; // paths asked for that have not arrived yet
        QStringList extras;     // to delete at the end
        int copied = 0;
        int failed = 0;
    };

    Pair *find(const QString &pairId);
    bool isSource(const Pair &pair) const { return pair.config.toSlave == m_master; }
    bool isReady(const Pair &pair) const;
    bool isSettled(const Pair &pair) const;
    static Pair idle(const Pair &pair);
    void sendPairs();
    void arm();
    void begin(Pair &pair, quint8 flags);
    void onList(const SyncList &list);
    void onNeed(const SyncNeed &need);
    void onEnd(const SyncEnd &end);
    void onDone(const SyncDone &done);
    void reportCopying(Pair &pair);
    void endPass(Pair &pair, const SyncStatus &status);
    void giveUp(Pair &pair, const QString &error);

    bool m_master = false;
    bool m_connected = false;
    QList<Pair> m_pairs; // in the order they were given, which is the order the other PC shows
    QHash<QString, SyncPair> m_remote; // the other PC's view of each pair, once it said so
    std::optional<QList<SyncPair>> m_sent;   // the pairs as last sent over this connection
    int m_nextFileId = kFirstFileId;
};

} // namespace floofy

Q_DECLARE_METATYPE(floofy::SyncStatus)
