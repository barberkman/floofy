#pragma once

#include "sync/FolderSync.h"

#include <QAbstractListModel>
#include <QDateTime>
#include <QSettings>
#include <QtQml/qqmlregistration.h>

// A sync pair as this PC knows it: the definition, the two folders and how its sync is doing.
struct SyncPairEntry
{
    QString id;
    QString name;
    int peerId = 0;       // the PC on the other end: a slave's id on the master, 0 on a slave
    bool toSlave = true;  // the master's folder is the source
    bool automatic = false;
    bool synced = false;  // a pass has completed (kept by the master)
    bool deleteExtras = false; // files the source does not have are deleted
    QString folder;       // this PC's folder, empty while not chosen
    QString remoteFolder; // the other PC's, as it last reported

    // Live, not saved:
    QString peerName;
    bool connected = false;
    floofy::SyncStatus status;
    QDateTime finishedAt; // when the last pass ended

    // The pair as the sync knows it.
    floofy::SyncPair definition() const { return { id, name, toSlave, automatic, synced, folder, deleteExtras }; }
};

// The sync pairs for the Sync page. On the master they are its own and are saved; on a slave
// they are the ones the connected master defined for it.
class SyncListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by App.syncPairs")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        PairIdRole = Qt::UserRole + 1,
        NameRole,
        PathTextRole,        // "D:\Work → Laptop: C:\Work"
        AutomaticRole,
        StatusTextRole,      // "Up to date · 14:32", "Copying 12 of 340", ...
        StatusToneRole,      // a DsBadge tone
        HasFolderRole,       // this PC's folder is chosen
        CanSyncRole,         // connected, both folders chosen and no pass running
        HeldRole,            // the last pass stopped to ask before ...
        ReplacesRole,        // ... replacing this many files
        DeletesRole,         // ... and deleting this many
        DeleteExtrasRole,    // the pair is set to delete
        DestinationNameRole, // the PC whose folder a pass changes
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_entries.size()); }
    const QList<SyncPairEntry> &entries() const { return m_entries; }
    const SyncPairEntry *find(const QString &id) const;

    // Whether this PC is the master of the pairs, which decides the side it is on in each.
    void setMaster(bool master);
    void load(QSettings &settings);
    void save(QSettings &settings) const;

    void add(const SyncPairEntry &entry);
    void update(const SyncPairEntry &entry);
    void remove(const QString &id);
    void removePeer(int peerId);
    // Replaces the whole list; pairs that stay as they are keep what is known of their sync.
    void reset(QList<SyncPairEntry> entries);
    void setPeer(int peerId, const QString &name, bool connected);
    void setStatus(const QString &id, const floofy::SyncStatus &status);

signals:
    void countChanged();

private:
    int rowOf(const QString &id) const;
    bool isSource(const SyncPairEntry &entry) const { return entry.toSlave == m_master; }
    QString pathText(const SyncPairEntry &entry) const;
    QString statusText(const SyncPairEntry &entry) const;
    QString statusTone(const SyncPairEntry &entry) const;
    bool canSync(const SyncPairEntry &entry) const;

    QList<SyncPairEntry> m_entries;
    bool m_master = false;
};
