#include <QtTest>

#include "core/Release.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace floofy;

class TestRelease : public QObject
{
    Q_OBJECT

private:
    const QString m_repository = "https://github.com/barberkman/floofy";

    // As GitHub answers, with the installer and the zip.
    static QJsonObject answer(const QString &version = "0.1.9")
    {
        const QString base = "https://github.com/barberkman/floofy/releases/download/v" + version + "/";
        const auto asset = [&](const QString &name, int size, char digit) {
            return QJsonObject{ { "name", name }, { "size", size }, { "digest", "sha256:" + QString(64, QChar(digit)) },
                                { "browser_download_url", base + name } };
        };
        return { { "tag_name", "v" + version }, { "draft", false }, { "prerelease", false },
                 { "html_url", "https://example.com/somewhere/else" },
                 { "assets", QJsonArray{ asset("Floofy-v" + version + "-windows-x64.zip", 1000, 'a'),
                                         asset("Floofy-Setup-v" + version + ".exe", 2000, 'b') } } };
    }
    static QByteArray bytes(const QJsonObject &object) { return QJsonDocument(object).toJson(); }
    // The answer with one value of the installer changed.
    static QByteArray withInstaller(const QString &key, const QJsonValue &value)
    {
        QJsonObject object = answer();
        QJsonArray assets = object["assets"].toArray();
        QJsonObject installer = assets[1].toObject();
        installer[key] = value;
        assets[1] = installer;
        object["assets"] = assets;
        return bytes(object);
    }

private slots:
    void versionsAreComparedByNumber()
    {
        QVERIFY(isNewer("0.1.10", "0.1.9"));
        QVERIFY(isNewer("0.2.0", "0.1.99"));
        QVERIFY(isNewer("1.0.0", "0.99.99"));
        QVERIFY(isNewer("v0.1.9", "0.1.8"));
        QVERIFY(!isNewer("0.1.9", "0.1.9"));
        QVERIFY(!isNewer("0.1.9", "0.1.10"));
        QVERIFY(!isNewer("0.1.9", "")); // a development build
        QVERIFY(!isNewer("", "0.1.9"));
        for (const char *other : { "", "0.1", "0.1.9.1", "0.1.9-beta", " 0.1.9", "0.1.9\n", "..", "0.1.x", "0.1.99999999999" })
            QVERIFY2(!isVersion(other), other);
    }

    void theInstallerIsFound()
    {
        const std::optional<Release> release = parseRelease(bytes(answer()), m_repository);
        QVERIFY(release);
        QCOMPARE(release->version, QString("0.1.9"));
        QCOMPARE(release->installer, QUrl("https://github.com/barberkman/floofy/releases/download/v0.1.9/Floofy-Setup-v0.1.9.exe"));
        QCOMPARE(release->size, 2000);
        QCOMPARE(release->sha256, QByteArray(32, '\xbb'));
        // Not the address in the answer: this one goes to a browser.
        QCOMPARE(release->page, QUrl("https://github.com/barberkman/floofy/releases/tag/v0.1.9"));
    }

    void anInstallerThatCannotBeCheckedIsNotOffered_data()
    {
        QTest::addColumn<QByteArray>("json");
        QJsonObject none = answer();
        none["assets"] = QJsonArray{ none["assets"].toArray()[0] };
        QTest::newRow("no installer") << bytes(none);
        QTest::newRow("no checksum") << withInstaller("digest", QJsonValue::Null);
        QTest::newRow("short checksum") << withInstaller("digest", "sha256:" + QString(63, 'b'));
        QTest::newRow("long checksum") << withInstaller("digest", "sha256:" + QString(65, 'b'));
        QTest::newRow("another checksum") << withInstaller("digest", "md5:" + QString(64, 'b'));
        QTest::newRow("another name") << withInstaller("name", "Floofy-Setup-v0.1.8.exe");
        QTest::newRow("another server") << withInstaller("browser_download_url", "https://example.com/Floofy-Setup-v0.1.9.exe");
        QTest::newRow("another repository") << withInstaller("browser_download_url", "https://github.com/someone/floofy/releases/download/v0.1.9/Floofy-Setup-v0.1.9.exe");
        QTest::newRow("not HTTPS") << withInstaller("browser_download_url", "http://github.com/barberkman/floofy/releases/download/v0.1.9/Floofy-Setup-v0.1.9.exe");
        QTest::newRow("no size") << withInstaller("size", QJsonValue::Null);
        QTest::newRow("a huge size") << withInstaller("size", 1e15);
    }
    void anInstallerThatCannotBeCheckedIsNotOffered()
    {
        QFETCH(QByteArray, json);
        const std::optional<Release> release = parseRelease(json, m_repository);
        QVERIFY(release); // there is a page about it
        QVERIFY(release->installer.isEmpty());
        QVERIFY(release->sha256.isEmpty());
    }

    void otherAnswersAreRefused_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::newRow("nothing") << QByteArray();
        QTest::newRow("a web page") << QByteArray("<html></html>");
        QTest::newRow("a list") << QByteArray("[1, 2]");
        QTest::newRow("cut off") << bytes(answer()).left(100);
        QTest::newRow("an error") << QByteArray(R"({"message": "API rate limit exceeded"})");
        for (const char *tag : { "0.1.9", "latest", "v0.1", "v0.1.9/../../x", "" }) {
            QJsonObject object = answer();
            object["tag_name"] = tag;
            QTest::addRow("tag '%s'", tag) << bytes(object);
        }
        for (const char *key : { "draft", "prerelease" }) {
            QJsonObject object = answer();
            object[key] = true;
            QTest::newRow(key) << bytes(object);
        }
    }
    void otherAnswersAreRefused()
    {
        QFETCH(QByteArray, json);
        QVERIFY(!parseRelease(json, m_repository));
    }

    void onlyTheExactFileIsTheInstaller()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath("setup.exe");
        const auto write = [&](const QByteArray &data) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(data) == data.size());
        };
        const QByteArray data(100000, 'x');
        Release release;
        release.size = data.size();
        release.sha256 = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
        QVERIFY(!isInstallerOf(release, path)); // not there
        write(data);
        QVERIFY(isInstallerOf(release, path));
        write(data + 'x');
        QVERIFY(!isInstallerOf(release, path));
        write(data.left(data.size() - 1));
        QVERIFY(!isInstallerOf(release, path));
        write(data.left(data.size() - 1) + 'y');
        QVERIFY(!isInstallerOf(release, path));
        write(data);
        release.sha256.clear();
        QVERIFY(!isInstallerOf(release, path));
    }
};

QTEST_GUILESS_MAIN(TestRelease)
#include "tst_release.moc"
