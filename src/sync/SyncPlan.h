#pragma once

#include "core/Protocol.h"

#include <QList>
#include <QStringList>

// Comparing two folders for a one-way sync. Nothing here talks to the network.
namespace floofy {

// A file that is still arriving carries this suffix; such files are never synced themselves.
inline const QString kSyncPartSuffix = QStringLiteral(".floofypart");

// What the destination has to do to match the source.
struct SyncPlan
{
    QStringList need;   // paths the source must send: missing here, or different
    int replaces = 0;   // how many of those overwrite a file that is here
    QStringList extras; // paths here that the source does not have
};

// Every file below root, as paths relative to it with '/' between the parts.
QList<SyncEntry> scanFolder(const QString &root);
// Folders below root that cannot be listed, relative to it; root itself is "". scanFolder finds
// nothing in them, which must not be taken for empty.
QStringList unreadableFolders(const QString &root);
SyncPlan planSync(const QList<SyncEntry> &source, const QList<SyncEntry> &destination);
// The extras that may be deleted: not what lies below a folder the source could not read, and not
// what a link or junction leads to, because that is not in this folder.
QStringList deletableExtras(const QStringList &extras, const QString &root, const QStringList &unreadable);
// A path from the other PC is only used when it cannot lead out of the folder it is relative to.
bool isSafeRelativePath(const QString &path);
// The same folder, or one inside the other.
bool foldersOverlap(const QString &a, const QString &b);

} // namespace floofy
