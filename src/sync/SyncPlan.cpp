#include "SyncPlan.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QHash>

#include <algorithm>
#include <filesystem>

namespace floofy {

namespace {
// FAT and exFAT round modified times, so a copy can be up to two seconds off its source.
constexpr qint64 kTimeToleranceMs = 2000;

bool canList(const QString &folder)
{
    QString path = QDir::toNativeSeparators(QDir(folder).absolutePath());
#ifdef Q_OS_WIN
    // With this prefix Windows takes paths longer than 260 characters.
    path = path.startsWith("\\\\") ? "\\\\?\\UNC" + path.mid(1) : "\\\\?\\" + path;
#endif
    std::error_code error;
    const std::filesystem::directory_iterator it(std::filesystem::path(path.toStdWString()), error);
    return !error;
}

// Whether a link or junction lies on the way from root to that folder below it. known remembers
// the answers, as many files share their folders.
bool isBehindLink(const QDir &root, const QString &folder, QHash<QString, bool> &known)
{
    if (folder.isEmpty())
        return false;
    const auto it = known.constFind(folder);
    if (it != known.cend())
        return *it;
    const QFileInfo info(root.filePath(folder));
    const bool result = info.isSymLink() || info.isJunction()
        || isBehindLink(root, folder.section('/', 0, -2), known);
    known.insert(folder, result);
    return result;
}
} // namespace

QList<SyncEntry> scanFolder(const QString &root)
{
    QList<SyncEntry> entries;
    const QDir dir(root);
    QDirIterator it(root, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info = it.nextFileInfo();
        // The Finder writes the latter into every folder it shows, about that Mac only.
        if (info.fileName().endsWith(kSyncPartSuffix) || info.fileName() == ".DS_Store")
            continue;
        entries.append(SyncEntry{ dir.relativeFilePath(info.filePath()), quint64(info.size()),
                                  info.lastModified().toMSecsSinceEpoch() });
    }
    return entries;
}

QStringList unreadableFolders(const QString &root)
{
    if (!canList(root))
        return { QString("") };
    QStringList unreadable;
    const QDir dir(root);
    QDirIterator it(root, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString folder = it.next();
        if (!canList(folder))
            unreadable.append(dir.relativeFilePath(folder));
    }
    return unreadable;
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

QStringList deletableExtras(const QStringList &extras, const QString &root, const QStringList &unreadable)
{
    const QDir dir(root);
    QHash<QString, bool> leadsOut;
    QStringList deletable;
    for (const QString &path : extras) {
        const bool unknown = std::any_of(unreadable.cbegin(), unreadable.cend(), [&](const QString &folder) {
            return path.startsWith(folder + '/', Qt::CaseInsensitive);
        });
        if (!unknown && !isBehindLink(dir, path.section('/', 0, -2), leadsOut))
            deletable.append(path);
    }
    return deletable;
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
