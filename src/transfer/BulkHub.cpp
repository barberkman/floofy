#include "BulkHub.h"

#include <QBuffer>
#include <QCryptographicHash>

namespace floofy {

namespace {
QByteArray digest(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1);
}
} // namespace

void BulkHub::setReceiveFolder(const QString &folder)
{
    m_receiveFolder = folder;
    for (BulkPeer *peer : std::as_const(m_peers))
        peer->setReceiveFolder(folder);
}

BulkPeer *BulkHub::addPeer(int peerId)
{
    auto *peer = new BulkPeer(peerId, this);
    peer->setReceiveFolder(m_receiveFolder);
    connect(peer, &BulkPeer::readyChanged, this, &BulkHub::peerReadyChanged);
    connect(peer, &BulkPeer::clipboardReceived, this, &BulkHub::onClipboard);
    connect(peer, &BulkPeer::incomingStarted, this, &BulkHub::incomingStarted);
    connect(peer, &BulkPeer::progress, this, &BulkHub::transferProgress);
    connect(peer, &BulkPeer::finished, this, &BulkHub::transferFinished);
    connect(peer->sync(), &FolderSync::pairsReceived, this,
            [this, peerId](const QList<SyncPair> &pairs) { emit syncPairsReceived(peerId, pairs); });
    connect(peer->sync(), &FolderSync::statusChanged, this, &BulkHub::syncStatusChanged);
    peer->sync()->setPairs(syncPairsOf(peerId));
    m_peers.insert(peerId, peer);
    return peer;
}

void BulkHub::connectPeer(int peerId, const QString &address, quint16 port, const SecretKey &key)
{
    disconnectPeer(peerId);
    addPeer(peerId)->connectTo(address, port, key);
}

void BulkHub::adoptLink(Link *link)
{
    BulkPeer *peer = m_peers.value(kMasterPeer);
    if (!peer)
        peer = addPeer(kMasterPeer);
    peer->adopt(link);
}

void BulkHub::disconnectPeer(int peerId)
{
    delete m_peers.take(peerId); // fails its transfers and reports it gone
}

void BulkHub::disconnectAll()
{
    const QList<int> ids = m_peers.keys();
    for (int id : ids)
        disconnectPeer(id);
}

void BulkHub::sendClipboardText(const QString &text)
{
    const QByteArray data = text.toUtf8();
    if (data.size() <= kMaxClipboardSize)
        broadcast(ClipboardKind::Text, data, -1);
}

void BulkHub::sendClipboardImage(const QImage &image)
{
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    if (image.save(&buffer, "PNG") && data.size() <= kMaxClipboardSize)
        broadcast(ClipboardKind::Png, data, -1);
}

void BulkHub::broadcast(quint8 kind, const QByteArray &data, int exceptPeer)
{
    // Windows reports one copy several times, and a clipboard set from here reports back too.
    const QByteArray contentDigest = digest(data);
    if (kind == m_lastKind && contentDigest == m_lastDigest && exceptPeer < 0)
        return;
    m_lastKind = kind;
    m_lastDigest = contentDigest;
    for (auto it = m_peers.cbegin(); it != m_peers.cend(); ++it) {
        if (it.key() != exceptPeer)
            it.value()->sendClipboard(kind, data);
    }
}

// Another PC copied something: apply it here and, on the master, pass it on to the other
// slaves so every PC ends up with the same clipboard.
void BulkHub::onClipboard(int peerId, quint8 kind, const QByteArray &data)
{
    if (kind == ClipboardKind::Text) {
        emit clipboardReceived(QString::fromUtf8(data), QImage());
    } else if (kind == ClipboardKind::Png) {
        const QImage image = QImage::fromData(data, "PNG");
        if (image.isNull())
            return;
        emit clipboardReceived(QString(), image);
    } else {
        return;
    }
    broadcast(kind, data, peerId);
}

void BulkHub::sendFile(int transferId, int peerId, const QString &path)
{
    if (BulkPeer *peer = m_peers.value(peerId))
        peer->sendFile(transferId, path);
    else
        emit transferFinished(transferId, false, tr("Not connected"));
}

void BulkHub::cancelTransfer(int transferId)
{
    for (BulkPeer *peer : std::as_const(m_peers)) {
        if (peer->cancel(transferId))
            return;
    }
}

void BulkHub::setSyncPairs(const QList<SyncPairConfig> &pairs)
{
    m_syncPairs = pairs;
    for (auto it = m_peers.cbegin(); it != m_peers.cend(); ++it)
        it.value()->sync()->setPairs(syncPairsOf(it.key()));
}

QList<SyncPairConfig> BulkHub::syncPairsOf(int peerId) const
{
    QList<SyncPairConfig> pairs;
    for (const SyncPairConfig &config : m_syncPairs) {
        if (config.peerId == peerId)
            pairs.append(config);
    }
    return pairs;
}

void BulkHub::startSync(const QString &pairId, quint8 flags)
{
    for (const SyncPairConfig &config : std::as_const(m_syncPairs)) {
        if (config.pair.id != pairId)
            continue;
        if (BulkPeer *peer = m_peers.value(config.peerId))
            peer->sync()->start(pairId, flags);
        return;
    }
}

} // namespace floofy
