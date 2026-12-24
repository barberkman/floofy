#include <QtTest>

#include "WindowsTools.h"
#include "sync/SyncPlan.h"

#include <QTemporaryDir>

using namespace floofy;

namespace {

void writeFile(const QString &path, const QByteArray &content)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(content);
}

} // namespace

class TestSyncPlan : public QObject
{
    Q_OBJECT

private slots:
    void onlyMissingAndChangedFilesAreNeeded()
    {
        const QList<SyncEntry> source = {
            { "same.txt", 10, 100000 },
            { "new.txt", 5, 100000 },
            { "bigger.txt", 20, 100000 },
            { "newer.txt", 10, 200000 },
            { "sub/deep/rounded.txt", 10, 101500 }, // within the two seconds a FAT drive rounds by
        };
        const QList<SyncEntry> destination = {
            { "same.txt", 10, 100000 },
            { "bigger.txt", 10, 100000 },
            { "newer.txt", 10, 100000 },
            { "sub/deep/rounded.txt", 10, 100000 },
            { "only-here.txt", 1, 1 },
            { "sub/also-only-here.txt", 1, 1 },
        };

        const SyncPlan plan = planSync(source, destination);
        QCOMPARE(plan.need, QStringList({ "new.txt", "bigger.txt", "newer.txt" }));
        QCOMPARE(plan.replaces, 2);
        QCOMPARE(plan.extras, QStringList({ "only-here.txt", "sub/also-only-here.txt" }));
    }

    void identicalFoldersNeedNothing()
    {
        const QList<SyncEntry> files = { { "a.txt", 1, 1000 }, { "b/c.txt", 2, 2000 } };
        const SyncPlan plan = planSync(files, files);
        QVERIFY(plan.need.isEmpty());
        QCOMPARE(plan.replaces, 0);
        QVERIFY(plan.extras.isEmpty());

        const SyncPlan intoEmpty = planSync(files, {});
        QCOMPARE(intoEmpty.need, QStringList({ "a.txt", "b/c.txt" }));
        QCOMPARE(intoEmpty.replaces, 0);
    }

    void namesMatchWhateverTheirCase()
    {
        const SyncPlan same = planSync({ { "Docs/Report.TXT", 10, 1000 } }, { { "docs/report.txt", 10, 1000 } });
        QVERIFY(same.need.isEmpty());
        QVERIFY(same.extras.isEmpty());

        const SyncPlan changed = planSync({ { "Docs/Report.TXT", 11, 1000 } }, { { "docs/report.txt", 10, 1000 } });
        QCOMPARE(changed.need, QStringList({ "Docs/Report.TXT" }));
        QCOMPARE(changed.replaces, 1);
        QVERIFY(changed.extras.isEmpty());
    }

    void pathsThatCouldLeaveTheFolderAreRefused()
    {
        QVERIFY(isSafeRelativePath("report.pdf"));
        QVERIFY(isSafeRelativePath("sub folder/deep/rapor \u015fubat.pdf"));
        QVERIFY(isSafeRelativePath(".hidden/.config"));

        QVERIFY(!isSafeRelativePath(""));
        QVERIFY(!isSafeRelativePath(".."));
        QVERIFY(!isSafeRelativePath("../outside.txt"));
        QVERIFY(!isSafeRelativePath("sub/../../outside.txt"));
        QVERIFY(!isSafeRelativePath("sub/.. /outside.txt"));
        QVERIFY(!isSafeRelativePath("./here.txt"));
        QVERIFY(!isSafeRelativePath("/rooted.txt"));
        QVERIFY(!isSafeRelativePath("//server/share/file.txt"));
        QVERIFY(!isSafeRelativePath("C:/Windows/file.txt"));
        QVERIFY(!isSafeRelativePath("sub\\file.txt"));
        QVERIFY(!isSafeRelativePath("sub//file.txt"));
        QVERIFY(!isSafeRelativePath("sub/"));
        QVERIFY(!isSafeRelativePath("file.txt:stream"));
        QVERIFY(!isSafeRelativePath(QString("bad\nname.txt")));
        QVERIFY(!isSafeRelativePath("what?.txt"));
    }

    void foldersInsideEachOtherOverlap()
    {
        QVERIFY(foldersOverlap("C:/Work", "C:/Work"));
        QVERIFY(foldersOverlap("C:/Work", "c:/work/"));
        QVERIFY(foldersOverlap("C:/Work", "C:/Work/Project"));
        QVERIFY(foldersOverlap("C:/Work/Project/Deep", "C:/Work"));
        QVERIFY(foldersOverlap("C:/", "C:/Work"));

        QVERIFY(!foldersOverlap("C:/Work", "C:/Workshop"));
        QVERIFY(!foldersOverlap("C:/Work/A", "C:/Work/B"));
        QVERIFY(!foldersOverlap("C:/Work", "D:/Work"));
    }

    void aScanListsEveryFileBelowTheFolder()
    {
        QTemporaryDir folder;
        writeFile(folder.filePath("top.txt"), "12345");
        writeFile(folder.filePath("sub/deep/inner.bin"), QByteArray(3000, 'x'));
        writeFile(folder.filePath("sub/arriving.txt" + kSyncPartSuffix), "half");
        QDir(folder.path()).mkpath("empty/folder");

        QList<SyncEntry> entries = scanFolder(folder.path());
        std::sort(entries.begin(), entries.end(),
                  [](const SyncEntry &a, const SyncEntry &b) { return a.path < b.path; });
        QCOMPARE(entries.size(), 2);
        QCOMPARE(entries[0].path, QString("sub/deep/inner.bin"));
        QCOMPARE(entries[0].size, 3000ull);
        QCOMPARE(entries[1].path, QString("top.txt"));
        QCOMPARE(entries[1].size, 5ull);
        QCOMPARE(entries[1].mtime, QFileInfo(folder.filePath("top.txt")).lastModified().toMSecsSinceEpoch());

        QVERIFY(scanFolder(folder.filePath("empty")).isEmpty());
    }

    void foldersThatCannotBeListedAreReported()
    {
        QTemporaryDir folder;
        writeFile(folder.filePath("sub/private/a.txt"), "a");
        writeFile(folder.filePath("sub/open/b.txt"), "b");
        QDir(folder.path()).mkpath("empty");
        // Longer than the 260 characters Windows takes without a prefix.
        QString deep = folder.path();
        for (int i = 0; i < 4; ++i)
            deep += "/" + QString(80, QChar('a' + i));
        writeFile(deep + "/c.txt", "c");
        QVERIFY(QFile::exists(deep + "/c.txt"));
        QVERIFY(unreadableFolders(folder.path()).isEmpty());

        {
            const Unreadable denied(folder.filePath("sub/private"));
            QVERIFY(denied.ok);
            QCOMPARE(unreadableFolders(folder.path()), QStringList({ "sub/private" }));
        }
        QVERIFY(unreadableFolders(folder.path()).isEmpty());

        // The folder itself is reported as an empty path.
        QCOMPARE(unreadableFolders(folder.filePath("missing")), QStringList({ "" }));
    }

    void extrasOutOfReachAreNotDeleted()
    {
        QTemporaryDir folder;
        QTemporaryDir elsewhere;
        writeFile(folder.filePath("plain.txt"), "x");
        writeFile(folder.filePath("sub/inner.txt"), "x");
        writeFile(elsewhere.filePath("deep/photo.jpg"), "x");
        QVERIFY(run("cmd", { "/c", "mklink", "/J", QDir::toNativeSeparators(folder.filePath("linked")),
                             QDir::toNativeSeparators(elsewhere.path()) }));

        const QStringList extras = { "plain.txt", "sub/inner.txt", "linked/deep/photo.jpg", "Private/a.txt",
                                     "private/deep/b.txt", "private.txt" };
        // What the source could not read may well still be there; what is behind a junction is
        // not in this folder at all.
        QCOMPARE(deletableExtras(extras, folder.path(), { "private" }),
                 QStringList({ "plain.txt", "sub/inner.txt", "private.txt" }));
        QCOMPARE(deletableExtras({ "plain.txt" }, folder.path(), {}), QStringList({ "plain.txt" }));

        QVERIFY(QDir().rmdir(folder.filePath("linked"))); // only the junction, not what it leads to
        QVERIFY(QFile::exists(elsewhere.filePath("deep/photo.jpg")));
    }
};

QTEST_GUILESS_MAIN(TestSyncPlan)
#include "tst_syncplan.moc"
