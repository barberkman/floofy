#include "BulkPeer.h"

#include "core/Clock.h"
#include "sync/FolderSync.h"
#include "sync/SyncPlan.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QScopedValueRollback>
#include <QSysInfo>
#include <QTcpSocket>

#include <filesystem>

namespace floofy {

namespace {

constexpr int kChunkSize = 256 * 1024;
constexpr qint64 kSendBufferLimit = 1024 * 1024; // stop reading the file while this much is unsent
constexpr int kChunksPerTurn = 4;                // then let other events have a go
constexpr quint64 kReportIntervalUs = 100 * 1000;
constexpr int kAttemptTimeoutMs = 3000;
constexpr int kRetryDelayMs = 1000;

int s_nextIncomingId = -1; // only touched on the bulk thread

// The name comes from the other PC: keep only the file name and nothing Windows refuses.
QString safeName(QString name)
{
    name = QFileInfo(name.replace('\\', '/')).fileName();
    for (QChar &c : name) {
        if (c < QChar(0x20) || QString("<>:\"|?*").contains(c))
            c = '_';
    }
    return name.isEmpty() || name == "." || name == ".." ? QString("file") : name;
}

// "report.pdf", then "report (1).pdf", "report (2).pdf", ... whichever is free.
QString freePath(const QString &folder, const QString &name)
{
    const QFileInfo info(name);
    const QString suffix = info.suffix().isEmpty() ? QString() : "." + info.suffix();
    QString path = folder + "/" + name;
    for (int n = 1; QFile::exists(path) || QFile::exists(path + ".part"); ++n)
        path = QString("%1/%2 (%3)%4").arg(folder, info.completeBaseName()).arg(n).arg(suffix);
    return path;
}

} // namespace

BulkPeer::BulkPeer(int id, QObject *parent)
    : QObject(parent)
    , m_id(id)
    , m_sync(new FolderSync(this))
{
    m_attemptTimer.setSingleShot(true);
    m_retryTimer.setSingleShot(true);
    connect(&m_attemptTimer, &QTimer::timeout, this, &BulkPeer::linkLost); // a hanging attempt failed
    connect(&m_retryTimer, &QTimer::timeout, this, &BulkPeer::connectNow);

    connect(m_sync, &FolderSync::send, this, [this](const Message &message) {
        if (m_ready)
            m_link->send(message);
    });
    connect(m_sync, &FolderSync::sendFile, this,
            [this](int transferId, const QString &path, const QString &pairId, const QString &relativePath) {
        m_queue.append(Outgoing{ transferId, path, pairId, relativePath });
        pump();
    });
    connect(m_sync, &FolderSync::passStopped, this, &BulkPeer::dropSyncFiles);
}

BulkPeer::~BulkPeer()
{
    m_client = false; // no reconnecting from here on
    linkLost();
}

void BulkPeer::connectTo(const QString &address, quint16 port, const SecretKey &key)
{
    m_client = true;
    m_sync->setMaster(true);
    m_address = address;
    m_port = port;
    m_key = key;
    connectNow();
}

void BulkPeer::connectNow()
{
    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected, this, [this] {
        QTcpSocket *socket = m_socket;
        m_socket = nullptr;
        socket->disconnect(this);
        setLink(new Link(socket, true, m_key, Channel::Bulk));
        m_link->start();
    });
    connect(m_socket, &QTcpSocket::errorOccurred, this, &BulkPeer::linkLost);
    m_socket->connectToHost(m_address, m_port);
    m_attemptTimer.start(kAttemptTimeoutMs);
}

void BulkPeer::adopt(Link *link)
{
    if (m_link)
        linkLost(); // the master reconnected: the new connection replaces the old one
    setLink(link);
    if (!link->isReady())
        return linkLost(); // it died on the way here
    onLinkReady();
    link->resume();
}

void BulkPeer::setLink(Link *link)
{
    m_link = link;
    link->setParent(this);
    connect(link, &Link::ready, this, &BulkPeer::onLinkReady);
    connect(link, &Link::received, this, &BulkPeer::onMessage);
    connect(link, &Link::failed, this, &BulkPeer::linkLost);
    connect(link, &Link::bytesWritten, this, &BulkPeer::pump);
}

void BulkPeer::onLinkReady()
{
    m_link->send(Hello{ quint8(m_client ? Role::Master : Role::Slave), QSysInfo::machineHostName(), 0, 0 });
}

// The connection is gone (or never came up): everything in flight fails, and the master's
// side tries again shortly.
void BulkPeer::linkLost()
{
    const bool wasReady = m_ready;
    m_ready = false;
    m_attemptTimer.stop();
    m_retryTimer.stop();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    if (m_link) {
        m_link->disconnect(this);
        m_link->close();
        m_link->deleteLater();
        m_link = nullptr;
    }

    m_sync->setConnected(false); // its passes fail as a whole, before their files do one by one
    const QString reason = tr("Connection lost");
    if (m_sending) {
        m_sending.reset();
        finish(m_sendingId, false, reason);
    }
    for (const Outgoing &waiting : std::as_const(m_queue))
        finish(waiting.id, false, reason);
    m_queue.clear();
    for (auto it = m_awaitingResult.cbegin(); it != m_awaitingResult.cend(); ++it)
        finish(it.key(), false, reason);
    m_awaitingResult.clear();
    const QList<quint32> incoming = m_incoming.keys();
    for (quint32 wireId : incoming)
        failIncoming(wireId, reason, false);

    if (wasReady)
        emit readyChanged(m_id, false);
    if (m_client)
        m_retryTimer.start(kRetryDelayMs);
}

void BulkPeer::onMessage(const Message &message)
{
    if (std::holds_alternative<Hello>(message)) {
        if (m_ready)
            return;
        m_ready = true;
        m_attemptTimer.stop();
        emit readyChanged(m_id, true);
        m_sync->setConnected(true);
        pump();
        return;
    }
    if (!m_ready)
        return;

    if (const Clipboard *clipboard = std::get_if<Clipboard>(&message)) {
        emit clipboardReceived(m_id, clipboard->kind, clipboard->data);
    } else if (const FileBegin *begin = std::get_if<FileBegin>(&message)) {
        beginIncoming(*begin);
    } else if (const FileChunk *chunk = std::get_if<FileChunk>(&message)) {
        const auto it = m_incoming.find(chunk->id);
        if (it == m_incoming.end())
            return; // already failed or cancelled here
        if (it->file->write(chunk->data) != chunk->data.size())
            return failIncoming(chunk->id, tr("Could not write the file"), true);
        it->received += chunk->data.size();
        const quint64 now = nowUs();
        if (it->pair.isEmpty() && now - it->reportedAt >= kReportIntervalUs) {
            it->reportedAt = now;
            emit progress(it->localId, it->received, it->size);
        }
    } else if (const FileEnd *end = std::get_if<FileEnd>(&message)) {
        const auto it = m_incoming.find(end->id);
        if (it == m_incoming.end())
            return;
        if (it->received != it->size)
            return failIncoming(end->id, tr("The file arrived incomplete"), true);
        if (!it->pair.isEmpty()) {
            // A file of a sync pass takes the source's modified time, so the next pass finds
            // the two alike, and it replaces the file that was there.
            it->file->flush();
            it->file->setFileTime(QDateTime::fromMSecsSinceEpoch(it->mtime), QFileDevice::FileModificationTime);
            it->file->close();
            std::error_code error;
            std::filesystem::rename(it->file->filesystemFileName(), QFileInfo(it->finalPath).filesystemFilePath(), error);
            if (error)
                return failIncoming(end->id, QString(), true);
            const Incoming done = m_incoming.take(end->id);
            m_link->send(FileResult{ end->id, true });
            m_sync->fileReceived(done.pair, true);
            return;
        }
        it->file->close();
        if (!it->file->rename(it->finalPath))
            return failIncoming(end->id, tr("Could not save the file"), true);
        const Incoming done = m_incoming.take(end->id);
        m_link->send(FileResult{ end->id, true });
        emit progress(done.localId, done.size, done.size);
        emit finished(done.localId, true, done.finalPath);
    } else if (const FileCancel *cancelled = std::get_if<FileCancel>(&message)) {
        failIncoming(cancelled->id, tr("Cancelled on the other PC"), false);
    } else if (const FileResult *result = std::get_if<FileResult>(&message)) {
        // The receiver's verdict on a file we sent, or its request to stop sending one.
        const int id = int(result->id);
        if (m_awaitingResult.remove(id)) {
            finish(id, result->ok, result->ok ? QString() : tr("The other PC could not save the file"));
        } else if (m_sending && m_sendingId == id) {
            m_sending.reset();
            finish(id, false, tr("Cancelled on the other PC"));
            pump();
        }
    } else {
        m_sync->onMessage(message);
    }
}

// A file this PC was sending is done with. The files of a sync pass report to the sync, the
// user's own to the Files page.
void BulkPeer::finish(int transferId, bool ok, const QString &message)
{
    if (transferId >= FolderSync::kFirstFileId)
        m_sync->fileSent(transferId, ok);
    else
        emit finished(transferId, ok, message);
}

void BulkPeer::sendClipboard(quint8 kind, const QByteArray &data)
{
    if (m_ready)
        m_link->send(Clipboard{ kind, data });
}

void BulkPeer::sendFile(int transferId, const QString &path)
{
    m_queue.append(Outgoing{ transferId, path });
    pump();
}

// Feeds the file being sent into the socket, a few chunks at a time, for as long as the socket
// keeps up. Called again whenever the socket has written something. Between turns the thread
// returns to its event loop, so a cancel or a clipboard copy never waits for a whole file.
void BulkPeer::pump()
{
    // Sending flushes the socket, which reports bytesWritten, which calls this again.
    if (m_pumping)
        return;
    const QScopedValueRollback<bool> pumping(m_pumping, true);

    int turn = kChunksPerTurn;
    while (m_ready && m_link->bytesToWrite() < kSendBufferLimit) {
        if (turn-- == 0) {
            QMetaObject::invokeMethod(this, &BulkPeer::pump, Qt::QueuedConnection);
            return;
        }
        if (!m_sending) {
            if (m_queue.isEmpty())
                return;
            const Outgoing next = m_queue.takeFirst();
            auto file = std::make_unique<QFile>(next.path);
            if (!file->open(QIODevice::ReadOnly)) {
                finish(next.id, false, tr("Could not open the file"));
                continue;
            }
            m_sending = std::move(file);
            m_sendingId = next.id;
            m_sendingPair = next.pair;
            m_sent = 0;
            FileBegin begin{ quint32(next.id), quint64(m_sending->size()), QFileInfo(next.path).fileName() };
            if (!next.pair.isEmpty()) {
                begin.name = next.name;
                begin.pair = next.pair;
                begin.mtime = m_sending->fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
            }
            m_link->send(begin);
            // Sending is also how a dead connection is noticed, and that drops the file.
            if (!m_sending)
                continue;
        }

        const bool ownTransfer = m_sendingId < FolderSync::kFirstFileId; // shown on the Files page
        const qint64 size = m_sending->size();
        const QByteArray chunk = m_sending->read(kChunkSize);
        if (chunk.isEmpty()) {
            const bool complete = m_sent == size;
            m_sending.reset();
            if (complete) {
                m_awaitingResult.insert(m_sendingId, size); // first, so a dead connection fails it
                m_link->send(FileEnd{ quint32(m_sendingId) });
                if (ownTransfer)
                    emit progress(m_sendingId, size, size);
            } else {
                m_link->send(FileCancel{ quint32(m_sendingId) });
                finish(m_sendingId, false, tr("Could not read the file"));
            }
            continue;
        }
        m_link->send(FileChunk{ quint32(m_sendingId), chunk });
        m_sent += chunk.size();
        const quint64 now = nowUs();
        if (ownTransfer && now - m_sendReportedAt >= kReportIntervalUs) {
            m_sendReportedAt = now;
            emit progress(m_sendingId, m_sent, size);
        }
    }
}

bool BulkPeer::cancel(int transferId)
{
    const QString reason = tr("Cancelled");
    if (m_sending && m_sendingId == transferId) {
        m_sending.reset();
        if (m_ready)
            m_link->send(FileCancel{ quint32(transferId) });
        emit finished(transferId, false, reason);
        pump();
        return true;
    }
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].id == transferId) {
            m_queue.removeAt(i);
            emit finished(transferId, false, reason);
            return true;
        }
    }
    for (auto it = m_incoming.cbegin(); it != m_incoming.cend(); ++it) {
        if (it->localId == transferId) {
            failIncoming(it.key(), reason, true);
            return true;
        }
    }
    return false;
}

// A sync pass was given up. Its files must not linger: a later pass, perhaps between other
// folders, would take them for its own.
void BulkPeer::dropSyncFiles(const QString &pairId)
{
    m_queue.removeIf([&pairId](const Outgoing &waiting) { return waiting.pair == pairId; });
    const QList<quint32> incoming = m_incoming.keys();
    for (quint32 wireId : incoming) {
        if (m_incoming.value(wireId).pair == pairId)
            failIncoming(wireId, QString(), true);
    }
    if (m_sending && m_sendingPair == pairId) {
        m_sending.reset();
        if (m_ready)
            m_link->send(FileCancel{ quint32(m_sendingId) });
        pump();
    }
}

void BulkPeer::beginIncoming(const FileBegin &begin)
{
    if (m_incoming.contains(begin.id))
        return;
    Incoming incoming;
    incoming.size = qint64(begin.size);
    if (!begin.pair.isEmpty()) {
        // A file of a sync pass goes where the pass wants it; a file no pass asked for is refused.
        incoming.pair = begin.pair;
        incoming.mtime = begin.mtime;
        incoming.finalPath = m_sync->acceptFile(begin.pair, begin.name);
        if (incoming.finalPath.isEmpty()) {
            m_link->send(FileResult{ begin.id, false });
            return;
        }
        QDir().mkpath(QFileInfo(incoming.finalPath).path());
        incoming.file = std::make_shared<QFile>(incoming.finalPath + kSyncPartSuffix);
        const bool opened = incoming.file->open(QIODevice::WriteOnly);
        m_incoming.insert(begin.id, incoming);
        if (!opened)
            failIncoming(begin.id, QString(), true);
        return;
    }
    incoming.localId = s_nextIncomingId--;
    const QString name = safeName(begin.name);
    QDir().mkpath(m_receiveFolder);
    incoming.finalPath = freePath(m_receiveFolder, name);
    incoming.file = std::make_shared<QFile>(incoming.finalPath + ".part");
    const bool opened = incoming.file->open(QIODevice::WriteOnly);
    m_incoming.insert(begin.id, incoming);

    emit incomingStarted(incoming.localId, m_id, name, incoming.size);
    if (!opened) // a no-op if the transfer was cancelled from within the signal
        failIncoming(begin.id, tr("Could not create the file in %1").arg(m_receiveFolder), true);
}

// Gives up on a file that was arriving and deletes what was written. tellSender asks the
// other PC to stop sending it.
void BulkPeer::failIncoming(quint32 wireId, const QString &reason, bool tellSender)
{
    if (!m_incoming.contains(wireId))
        return;
    const Incoming failed = m_incoming.take(wireId);
    failed.file->close();
    failed.file->remove();
    if (tellSender && m_ready)
        m_link->send(FileResult{ wireId, false });
    if (failed.pair.isEmpty())
        emit finished(failed.localId, false, reason);
    else
        m_sync->fileReceived(failed.pair, false);
}

} // namespace floofy
