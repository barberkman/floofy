#include "SyncListModel.h"

#include <QDir>
#include <QLocale>

using floofy::SyncStatus;

int SyncListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant SyncListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size())
        return QVariant();
    const SyncPairEntry &entry = m_entries[index.row()];
    switch (role) {
    case PairIdRole: return entry.id;
    case NameRole: return entry.name;
    case PathTextRole: return pathText(entry);
    case AutomaticRole: return entry.automatic;
    case StatusTextRole: return statusText(entry);
    case StatusToneRole: return statusTone(entry);
    case HasFolderRole: return !entry.folder.isEmpty();
    case CanSyncRole: return canSync(entry);
    case HeldRole: return entry.status.state == SyncStatus::Held;
    case ReplacesRole: return entry.status.replaces;
    case DeletesRole: return entry.status.deletes;
    case DeleteExtrasRole: return entry.deleteExtras;
    case DestinationNameRole: return isSource(entry) ? entry.peerName : tr("this PC");
    }
    return QVariant();
}

QHash<int, QByteArray> SyncListModel::roleNames() const
{
    return {
        { PairIdRole, "pairId" },
        { NameRole, "name" },
        { PathTextRole, "pathText" },
        { AutomaticRole, "automatic" },
        { StatusTextRole, "statusText" },
        { StatusToneRole, "statusTone" },
        { HasFolderRole, "hasFolder" },
        { CanSyncRole, "canSync" },
        { HeldRole, "held" },
        { ReplacesRole, "replaces" },
        { DeletesRole, "deletes" },
        { DeleteExtrasRole, "deleteExtras" },
        { DestinationNameRole, "destinationName" },
    };
}

// Source first: "D:\Work → Laptop: C:\Work". This PC's own folder goes without a name.
QString SyncListModel::pathText(const SyncPairEntry &entry) const
{
    // A zero-width space after each separator lets a long path wrap there.
    const auto shown = [](const QString &folder) {
        return folder.isEmpty() ? tr("no folder yet") : QDir::toNativeSeparators(folder).replace("\\", "\\\u200b");
    };
    const QString here = shown(entry.folder);
    const QString there = tr("%1: %2").arg(entry.peerName, shown(entry.remoteFolder));
    return QString("%1 \u2192 %2").arg(isSource(entry) ? here : there, isSource(entry) ? there : here);
}

bool SyncListModel::canSync(const SyncPairEntry &entry) const
{
    const bool busy = entry.status.state == SyncStatus::Scanning || entry.status.state == SyncStatus::Copying;
    return entry.connected && !entry.folder.isEmpty() && !entry.remoteFolder.isEmpty() && !busy;
}

QString SyncListModel::statusText(const SyncPairEntry &entry) const
{
    if (!entry.connected)
        return tr("Not connected");
    if (entry.folder.isEmpty())
        return tr("Choose a folder on this PC");
    if (entry.remoteFolder.isEmpty())
        return tr("Waiting for a folder to be chosen on %1").arg(entry.peerName);

    const SyncStatus &status = entry.status;
    QStringList parts;
    switch (status.state) {
    case SyncStatus::Idle:
        return tr("Ready");
    case SyncStatus::Scanning:
        return tr("Checking\u2026");
    case SyncStatus::Copying:
        return tr("Copying %1 of %2").arg(status.done).arg(status.total);
    case SyncStatus::Held:
        if (status.replaces > 0)
            parts.append(tr("To replace: %1").arg(status.replaces));
        if (status.deletes > 0)
            parts.append(tr("To delete: %1").arg(status.deletes));
        return tr("%1. Press Sync to confirm.").arg(parts.join(" \u00b7 "));
    case SyncStatus::Failed:
        return status.error;
    case SyncStatus::Done:
        break;
    }
    if (status.copied > 0)
        parts.append(tr("%1 copied").arg(status.copied));
    if (status.deleted > 0)
        parts.append(tr("%1 deleted").arg(status.deleted));
    if (status.skipped > 0)
        parts.append(tr("%1 skipped").arg(status.skipped));
    if (parts.isEmpty())
        parts.append(tr("Up to date"));
    parts.append(QLocale().toString(entry.finishedAt.time(), QLocale::ShortFormat));
    return parts.join(" \u00b7 ");
}

QString SyncListModel::statusTone(const SyncPairEntry &entry) const
{
    if (!entry.connected)
        return "neutral";
    if (entry.folder.isEmpty() || entry.remoteFolder.isEmpty())
        return "warning";
    switch (entry.status.state) {
    case SyncStatus::Held: return "warning";
    case SyncStatus::Failed: return "danger";
    case SyncStatus::Done: return entry.status.skipped > 0 ? "warning" : "success";
    default: return "neutral";
    }
}

const SyncPairEntry *SyncListModel::find(const QString &id) const
{
    const int row = rowOf(id);
    return row >= 0 ? &m_entries[row] : nullptr;
}

int SyncListModel::rowOf(const QString &id) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id)
            return i;
    }
    return -1;
}

void SyncListModel::setMaster(bool master)
{
    m_master = master;
}

void SyncListModel::load(QSettings &settings)
{
    QList<SyncPairEntry> entries;
    const int size = settings.beginReadArray("syncPairs");
    for (int i = 0; i < size; ++i) {
        settings.setArrayIndex(i);
        SyncPairEntry entry;
        entry.id = settings.value("id").toString();
        entry.name = settings.value("name").toString();
        entry.peerId = settings.value("slave").toInt();
        entry.toSlave = settings.value("toSlave", true).toBool();
        entry.automatic = settings.value("automatic").toBool();
        entry.synced = settings.value("synced").toBool();
        entry.deleteExtras = settings.value("deleteExtras").toBool();
        entry.folder = settings.value("folder").toString();
        entry.remoteFolder = settings.value("remoteFolder").toString();
        entries.append(entry);
    }
    settings.endArray();
    reset(entries);
}

void SyncListModel::save(QSettings &settings) const
{
    settings.remove("syncPairs");
    settings.beginWriteArray("syncPairs", int(m_entries.size()));
    for (int i = 0; i < m_entries.size(); ++i) {
        const SyncPairEntry &entry = m_entries[i];
        settings.setArrayIndex(i);
        settings.setValue("id", entry.id);
        settings.setValue("name", entry.name);
        settings.setValue("slave", entry.peerId);
        settings.setValue("toSlave", entry.toSlave);
        settings.setValue("automatic", entry.automatic);
        settings.setValue("synced", entry.synced);
        settings.setValue("deleteExtras", entry.deleteExtras);
        settings.setValue("folder", entry.folder);
        settings.setValue("remoteFolder", entry.remoteFolder);
    }
    settings.endArray();
}

void SyncListModel::add(const SyncPairEntry &entry)
{
    beginInsertRows(QModelIndex(), int(m_entries.size()), int(m_entries.size()));
    m_entries.append(entry);
    endInsertRows();
    emit countChanged();
}

void SyncListModel::update(const SyncPairEntry &entry)
{
    const int row = rowOf(entry.id);
    if (row < 0)
        return;
    m_entries[row] = entry;
    emit dataChanged(index(row), index(row));
}

void SyncListModel::remove(const QString &id)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    beginRemoveRows(QModelIndex(), row, row);
    m_entries.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

void SyncListModel::removePeer(int peerId)
{
    QList<SyncPairEntry> kept;
    for (const SyncPairEntry &entry : std::as_const(m_entries)) {
        if (entry.peerId != peerId)
            kept.append(entry);
    }
    if (kept.size() != m_entries.size())
        reset(kept);
}

void SyncListModel::reset(QList<SyncPairEntry> entries)
{
    for (SyncPairEntry &entry : entries) {
        if (const SyncPairEntry *existing = find(entry.id)) {
            entry.peerName = existing->peerName;
            entry.connected = existing->connected;
            // With other folders or settings, a count waiting for confirmation is no longer true.
            if (entry.toSlave != existing->toSlave || entry.deleteExtras != existing->deleteExtras
                || entry.folder != existing->folder || entry.remoteFolder != existing->remoteFolder)
                continue;
            entry.status = existing->status;
            entry.finishedAt = existing->finishedAt;
        }
    }
    beginResetModel();
    m_entries = entries;
    endResetModel();
    emit countChanged();
}

void SyncListModel::setPeer(int peerId, const QString &name, bool connected)
{
    for (int row = 0; row < m_entries.size(); ++row) {
        SyncPairEntry &entry = m_entries[row];
        if (entry.peerId != peerId || (entry.peerName == name && entry.connected == connected))
            continue;
        entry.peerName = name;
        entry.connected = connected;
        emit dataChanged(index(row), index(row));
    }
}

void SyncListModel::setStatus(const QString &id, const SyncStatus &status)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    m_entries[row].status = status;
    if (status.state == SyncStatus::Done)
        m_entries[row].finishedAt = QDateTime::currentDateTime();
    emit dataChanged(index(row), index(row), { StatusTextRole, StatusToneRole, CanSyncRole, HeldRole, ReplacesRole, DeletesRole });
}
