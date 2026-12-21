#include "SyncPlan.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QHash>

namespace floofy {

namespace {
// FAT and exFAT round modified times, so a copy can be up to two seconds off its source.
constexpr qint64 kTimeToleranceMs = 2000;
} // namespace

QList<SyncEntry> scanFolder(const QString &root)
{
    QList<SyncEntry> entries;
    const QDir dir(root);
    QDirIterator it(root, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info = it.nextFileInfo();
        if (info.fileName().endsWith(kSyncPartSuffix))
            continue;
        entries.append(SyncEntry{ dir.relativeFilePath(info.filePath()), quint64(info.size()),
                                  info.lastModified().toMSecsSinceEpoch() });
    }
    return entries;
}

// Windows file names do not tell upper from lower case, so neither does the comparison.
SyncPlan planSync(const QList<SyncEntry> &source, const QList<SyncEntry> &destination)
{
    QHash<QString, const SyncEntry *> unmatched;
    for (const SyncEntry &entry : destination)
        unmatched.insert(entry.path.toLower(), &entry);

    SyncPlan plan;
    for (const SyncEntry &entry : source) {
        const SyncEntry *existing = unmatched.take(entry.path.toLower());
        if (existing && existing->size == entry.size && qAbs(existing->mtime - entry.mtime) <= kTimeToleranceMs)
            continue;
        plan.need.append(entry.path);
        plan.replaces += existing != nullptr;
    }
    for (const SyncEntry &entry : destination) {
        if (unmatched.contains(entry.path.toLower()))
            plan.extras.append(entry.path);
    }
    return plan;
}

bool isSafeRelativePath(const QString &path)
{
    const QStringList parts = path.split('/');
    for (const QString &part : parts) {
        // Windows drops dots and spaces at the end of a name, which would turn ".. " into "..".
        if (part.isEmpty() || part.endsWith('.') || part.endsWith(' '))
            return false;
        for (const QChar c : part) {
            if (c < QChar(0x20) || QString("<>:\"|?*\\").contains(c))
                return false;
        }
    }
    return true;
}

bool foldersOverlap(const QString &a, const QString &b)
{
    const auto withSlash = [](const QString &folder) {
        const QString path = QDir(folder).absolutePath().toLower();
        return path.endsWith('/') ? path : path + '/';
    };
    const QString first = withSlash(a);
    const QString second = withSlash(b);
    return first.startsWith(second) || second.startsWith(first);
}

} // namespace floofy
