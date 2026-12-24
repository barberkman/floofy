#pragma once

#include "BulkPeer.h"
#include "sync/FolderSync.h"

#include <QImage>

namespace floofy {

// Everything on the bulk thread: one BulkPeer per connected PC, the clipboard shared between
// all of them, file transfers and folder sync. On the master the peers are its slaves (by
// slave id); on a slave the only peer is the master (id 0). Called through queued connections.
class BulkHub : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    static constexpr int kMasterPeer = 0;

public slots:
    void setReceiveFolder(const QString &folder);
    // Master: open the bulk connection to a slave and keep it open.
    void connectPeer(int peerId, const QString &address, quint16 port, const floofy::SecretKey &key);
    // Slave: take over the bulk connection the master opened (see SlaveSession::bulkLinkReady).
    void adoptLink(floofy::Link *link);
    void disconnectPeer(int peerId);
    void disconnectAll();

    // This PC's clipboard changed: send it to every connected PC.
    void sendClipboardText(const QString &text);
    void sendClipboardImage(const QImage &image);

    void sendFile(int transferId, int peerId, const QString &path);
    void cancelTransfer(int transferId);

    // Every sync pair this PC takes part in, each with this PC's own folder.
    void setSyncPairs(const QList<floofy::SyncPairConfig> &pairs);
    // Runs a pass of that pair now; flags are SyncFlag values. Nothing happens while the pair
    // cannot sync (not connected, or a folder is not chosen yet).
    void startSync(const QString &pairId, quint8 flags);

signals:
    // That PC's view of the sync pairs: the definitions on a slave, the slave's folders on the master.
    void syncPairsReceived(int peerId, const QList<floofy::SyncPair> &pairs);
    void syncStatusChanged(const QString &pairId, const floofy::SyncStatus &status);
    void peerReadyChanged(int peerId, bool ready);
    // Another PC's clipboard arrived. image is set for pictures, text for text.
    void clipboardReceived(const QString &text, const QImage &image);
    void incomingStarted(int transferId, int peerId, const QString &name, qint64 size);
    void transferProgress(int transferId, qint64 done, qint64 total);
    void transferFinished(int transferId, bool ok, const QString &message);

private:
    BulkPeer *addPeer(int peerId);
    void broadcast(quint8 kind, const QByteArray &data, int exceptPeer);
    void onClipboard(int peerId, quint8 kind, const QByteArray &data);
    QList<SyncPairConfig> syncPairsOf(int peerId) const;

    QHash<int, BulkPeer *> m_peers;
    QString m_receiveFolder;
    QList<SyncPairConfig> m_syncPairs;
    // The last clipboard content sent or received, so the same content is not sent twice.
    quint8 m_lastKind = 0;
    QByteArray m_lastDigest;
};

} // namespace floofy
