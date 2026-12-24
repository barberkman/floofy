#include "FolderSync.h"

#include "SyncPlan.h"
#include "core/Clock.h"

#include <QDir>
#include <QFile>

#include <algorithm>
#include <utility>

namespace floofy {

namespace {

constexpr int kMaxEntries = 200000; // keeps the list well inside one frame
constexpr quint64 kReportIntervalUs = 100 * 1000;

SyncStatus failure(const QString &error)
{
    SyncStatus status;
    status.state = SyncStatus::Failed;
    status.error = error;
    return status;
}

SyncStatus held(int replaces, int deletes)
{
    SyncStatus status;
    status.state = SyncStatus::Held;
    status.replaces = replaces;
    status.deletes = deletes;
    return status;
}

QString missingFolder(const QString &folder)
{
    return FolderSync::tr("The folder %1 is missing").arg(QDir::toNativeSeparators(folder));
}

} // namespace

FolderSync::Pair *FolderSync::find(const QString &pairId)
{
    for (Pair &pair : m_pairs) {
        if (pair.config.id == pairId)
            return &pair;
    }
    return nullptr;
}

// Both PCs chose a folder, agree on the direction and can talk to each other.
bool FolderSync::isReady(const Pair &pair) const
{
    const SyncPair remote = m_remote.value(pair.config.id);
    return m_connected && !pair.config.folder.isEmpty() && !remote.folder.isEmpty()
        && remote.toSlave == pair.config.toSlave;
}

// Master: a pass has completed between exactly these two folders, so the next ones replace and
// delete without asking.
bool FolderSync::isSettled(const Pair &pair) const
{
    return m_master && pair.config.synced && m_remote.value(pair.config.id).folder == pair.remoteFolder;
}

// The pair without its pass.
FolderSync::Pair FolderSync::idle(const Pair &pair)
{
    Pair idle;
    idle.config = pair.config;
    idle.remoteFolder = pair.remoteFolder;
    idle.armed = pair.armed;
    return idle;
}

void FolderSync::setPairs(const QList<SyncPairConfig> &pairs)
{
    for (Pair &pair : m_pairs) {
        const auto it = std::find_if(pairs.cbegin(), pairs.cend(), [&pair](const SyncPairConfig &config) {
            return config.pair.id == pair.config.id;
        });
        const bool sameFolders = it != pairs.cend() && it->pair.folder == pair.config.folder
            && it->pair.toSlave == pair.config.toSlave;
        if (sameFolders && it->pair.deleteExtras == pair.config.deleteExtras)
            continue;
        pair.armed = false; // with other settings it starts afresh
        // On a slave deleteExtras is only news of a change the master has already acted on.
        if (sameFolders && !m_master)
            continue;
        // What the running pass planned is about the old settings.
        pair.again.reset();
        if (pair.running)
            giveUp(pair, tr("The pair was changed during the sync"));
    }

    QList<Pair> updated;
    for (const SyncPairConfig &config : pairs) {
        const Pair *existing = find(config.pair.id);
        Pair pair = existing ? *existing : Pair(); // a running pass goes on
        pair.config = config.pair;
        pair.remoteFolder = config.remoteFolder;
        updated.append(pair);
    }
    m_pairs = updated;
    sendPairs();
    arm();
}

void FolderSync::setConnected(bool connected)
{
    m_connected = connected;
    if (connected)
        return sendPairs();

    m_sent.reset();
    m_remote.clear();
    for (Pair &pair : m_pairs) {
        pair.armed = false;
        pair.again.reset();
        if (pair.running)
            endPass(pair, failure(tr("Connection lost")));
    }
}

// Tells the other PC about the pairs, unless it already knows exactly this.
void FolderSync::sendPairs()
{
    if (!m_connected)
        return;
    QList<SyncPair> pairs;
    for (const Pair &pair : std::as_const(m_pairs))
        pairs.append(pair.config);
    if (m_sent && *m_sent == pairs)
        return;
    m_sent = pairs;
    emit send(SyncPairs{ pairs });
}

// Pairs that sync by themselves start a pass the moment they can.
void FolderSync::arm()
{
    for (Pair &pair : m_pairs) {
        const bool armed = isReady(pair) && pair.config.automatic && isSource(pair);
        const bool start = armed && !pair.armed;
        pair.armed = armed;
        if (start)
            begin(pair, 0);
    }
}

void FolderSync::start(const QString &pairId, quint8 flags)
{
    Pair *pair = find(pairId);
    if (!pair || !isReady(*pair))
        return;
    if (isSource(*pair))
        begin(*pair, flags);
    else
        emit send(SyncStart{ pairId, flags });
}

void FolderSync::onMessage(const Message &message)
{
    if (const SyncPairs *pairs = std::get_if<SyncPairs>(&message)) {
        const QHash<QString, SyncPair> previous = std::exchange(m_remote, {});
        for (const SyncPair &pair : pairs->pairs)
            m_remote.insert(pair.id, pair);
        for (Pair &pair : m_pairs) {
            if (m_remote.value(pair.config.id).folder != previous.value(pair.config.id).folder)
                pair.armed = false; // another folder over there: it starts afresh
        }
        emit pairsReceived(pairs->pairs);
        arm();
    } else if (const SyncStart *start = std::get_if<SyncStart>(&message)) {
        Pair *pair = find(start->id);
        if (pair && isSource(*pair) && isReady(*pair))
            begin(*pair, start->flags);
    } else if (const SyncList *list = std::get_if<SyncList>(&message)) {
        onList(*list);
    } else if (const SyncNeed *need = std::get_if<SyncNeed>(&message)) {
        onNeed(*need);
    } else if (const SyncEnd *end = std::get_if<SyncEnd>(&message)) {
        onEnd(*end);
    } else if (const SyncDone *done = std::get_if<SyncDone>(&message)) {
        onDone(*done);
    }
}

// Source: scan the folder and offer the list to the destination.
void FolderSync::begin(Pair &pair, quint8 flags)
{
    if (pair.running) {
        pair.again = quint8(pair.again.value_or(0) | flags);
        return;
    }
    pair.running = true;
    SyncStatus status;
    status.state = SyncStatus::Scanning;
    emit statusChanged(pair.config.id, status);

    // A folder that is gone must not look like an empty one: a pass with Delete would then
    // empty the destination.
    if (!QDir(pair.config.folder).exists())
        return giveUp(pair, missingFolder(pair.config.folder));
    const QList<SyncEntry> entries = scanFolder(pair.config.folder);
    if (entries.size() > kMaxEntries)
        return giveUp(pair, tr("The folder holds more than %1 files").arg(kMaxEntries));
    // After the scan, so that a drive that went away during it does not pass for an empty one.
    const QStringList unreadable = unreadableFolders(pair.config.folder);
    if (unreadable.contains(QString()))
        return giveUp(pair, tr("The folder %1 cannot be read").arg(QDir::toNativeSeparators(pair.config.folder)));
    for (const SyncEntry &entry : entries)
        pair.listed.insert(entry.path);

    // Deleting is a setting of the pair, not something a request can ask for.
    bool confirmed = flags & SyncFlag::Confirmed;
    // A source without any files would empty the destination: that is asked every time.
    if (isSettled(pair) && !entries.isEmpty())
        confirmed = true;
    const bool deleteExtras = m_master && pair.config.deleteExtras;
    emit send(SyncList{ pair.config.id,
                        quint8((confirmed ? SyncFlag::Confirmed : 0) | (deleteExtras ? SyncFlag::Delete : 0)),
                        entries, unreadable, m_remote.value(pair.config.id).folder });
}

// Destination: compare the source's list with this folder and ask for what differs.
void FolderSync::onList(const SyncList &list)
{
    Pair *pair = find(list.id);
    if (!pair || isSource(*pair) || pair->config.folder.isEmpty()) {
        emit send(SyncDone{ list.id, 0, 0, 0, tr("The other PC has no folder for this pair") });
        return;
    }
    const SyncPair config = pair->config;
    *pair = idle(*pair);
    pair->running = true;
    pair->failed = int(list.unreadable.size());
    SyncStatus status;
    status.state = SyncStatus::Scanning;
    emit statusChanged(list.id, status);

    if (!QDir(config.folder).exists())
        return giveUp(*pair, missingFolder(config.folder));
    QList<SyncEntry> offered;
    for (const SyncEntry &entry : list.entries) {
        if (isSafeRelativePath(entry.path))
            offered.append(entry);
        else
            ++pair->failed;
    }
    const SyncPlan plan = planSync(offered, scanFolder(config.folder));

    const bool deleteExtras = m_master ? config.deleteExtras : (list.flags & SyncFlag::Delete) != 0;
    const QStringList extras = deleteExtras ? deletableExtras(plan.extras, config.folder, list.unreadable)
                                            : QStringList();

    // The first pass of a pair may be going the wrong way: ask before replacing or deleting anything.
    const bool confirmed = list.destination == config.folder
        && ((list.flags & SyncFlag::Confirmed) || (isSettled(*pair) && !list.entries.isEmpty()));
    if (!confirmed && (plan.replaces > 0 || !extras.isEmpty())) {
        emit send(SyncNeed{ list.id, true, quint32(plan.replaces), quint32(extras.size()), {} });
        return endPass(*pair, held(plan.replaces, int(extras.size())));
    }

    pair->total = int(plan.need.size());
    pair->expected = QSet<QString>(plan.need.cbegin(), plan.need.cend());
    pair->extras = extras;
    emit send(SyncNeed{ list.id, false, quint32(plan.replaces), quint32(extras.size()), plan.need });
    reportCopying(*pair);
}

// Source: send what the destination asked for.
void FolderSync::onNeed(const SyncNeed &need)
{
    Pair *pair = find(need.id);
    if (!pair || !pair->running || !isSource(*pair))
        return;
    if (need.held)
        return endPass(*pair, held(int(need.replaces), int(need.deletes)));

    QList<std::pair<int, QString>> files;
    for (const QString &path : need.paths) {
        if (!pair->listed.contains(path))
            continue; // never offered, so not this pass's to send
        const int fileId = m_nextFileId++;
        pair->sending.insert(fileId);
        files.append({ fileId, path });
    }
    pair->listed.clear();
    pair->total = int(files.size());
    reportCopying(*pair);

    const QString pairId = pair->config.id;
    const QString folder = pair->config.folder;
    if (files.isEmpty()) {
        emit send(SyncEnd{ pairId });
        return;
    }
    // A file that cannot be opened is reported back before sendFile returns, so every id is
    // on record by now.
    for (const auto &[fileId, path] : std::as_const(files)) {
        if (!pair->sending.contains(fileId))
            return; // the connection broke while sending, and the pass with it
        emit sendFile(fileId, folder + '/' + path, pairId, path);
    }
}

void FolderSync::fileSent(int transferId, bool)
{
    for (Pair &pair : m_pairs) {
        if (!pair.sending.remove(transferId))
            continue;
        ++pair.done;
        reportCopying(pair);
        if (pair.sending.isEmpty())
            emit send(SyncEnd{ pair.config.id });
        return;
    }
}

QString FolderSync::acceptFile(const QString &pairId, const QString &relativePath)
{
    Pair *pair = find(pairId);
    if (!pair || !pair->running || !pair->expected.remove(relativePath))
        return QString();
    return pair->config.folder + '/' + relativePath;
}

void FolderSync::fileReceived(const QString &pairId, bool ok)
{
    Pair *pair = find(pairId);
    if (!pair || !pair->running)
        return;
    ++pair->done;
    ++(ok ? pair->copied : pair->failed);
    reportCopying(*pair);
}

// Destination: everything that could be sent has arrived. Clean up if that was asked for,
// then report.
void FolderSync::onEnd(const SyncEnd &end)
{
    Pair *pair = find(end.id);
    if (!pair || !pair->running || isSource(*pair))
        return;
    SyncStatus status;
    status.state = SyncStatus::Done;
    status.copied = pair->copied;
    status.skipped = pair->failed + int(pair->expected.size()); // the source could not read the rest
    status.pair = pair->config;

    const QDir folder(pair->config.folder);
    for (const QString &path : std::as_const(pair->extras)) {
        if (!QFile::moveToTrash(folder.filePath(path))) {
            ++status.skipped;
            continue;
        }
        ++status.deleted;
        // Directories this emptied go too; rmdir refuses the ones that still hold something.
        QString parent = path.section('/', 0, -2);
        while (!parent.isEmpty() && folder.rmdir(parent))
            parent = parent.section('/', 0, -2);
    }

    emit send(SyncDone{ end.id, quint32(status.copied), quint32(status.deleted), quint32(status.skipped), QString() });
    endPass(*pair, status);
}

// Source: the destination's result. Either side: the other one gave the pass up.
void FolderSync::onDone(const SyncDone &done)
{
    Pair *pair = find(done.id);
    if (!pair)
        return;
    if (!done.error.isEmpty())
        return endPass(*pair, failure(done.error));
    if (!pair->running || !isSource(*pair))
        return;
    SyncStatus status;
    status.state = SyncStatus::Done;
    status.copied = int(done.copied);
    status.deleted = int(done.deleted);
    status.skipped = int(done.failed);
    status.pair = pair->config;
    endPass(*pair, status);
}

// Progress, at most ten times a second.
void FolderSync::reportCopying(Pair &pair)
{
    const quint64 now = nowUs();
    if (pair.done > 0 && pair.done < pair.total && now - pair.reportedAt < kReportIntervalUs)
        return;
    pair.reportedAt = now;
    SyncStatus status;
    status.state = SyncStatus::Copying;
    status.done = pair.done;
    status.total = pair.total;
    emit statusChanged(pair.config.id, status);
}

// The pass is over, however it went. A pass that was asked for meanwhile starts now.
void FolderSync::endPass(Pair &pair, const SyncStatus &status)
{
    const QString pairId = pair.config.id;
    const std::optional<quint8> again = pair.again;
    pair = idle(pair);
    if (status.state == SyncStatus::Failed)
        emit passStopped(pairId);
    emit statusChanged(pairId, status);

    Pair *same = find(pairId); // whoever listens may have changed the pairs
    if (again && same && isReady(*same))
        begin(*same, *again);
}

// This PC cannot go on with the pass: say so here and to the other PC.
void FolderSync::giveUp(Pair &pair, const QString &error)
{
    emit send(SyncDone{ pair.config.id, 0, 0, 0, error });
    endPass(pair, failure(error));
}

} // namespace floofy
