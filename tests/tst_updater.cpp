#include <QtTest>

#include "net/Updater.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>

using namespace floofy;

namespace {

// Stands in for GitHub: describes one release and has its installer.
struct GitHub : QTcpServer
{
    QString version = "0.2.0";
    QByteArray installer = QByteArray(300000, 'x');
    QByteArray served;          // what is really sent; empty: the installer
    QByteArray answer;          // instead of the release's description
    bool silent = false;        // takes connections but says nothing
    QList<QByteArray> requests; // whole headers

    GitHub()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                        return;
                    requests.append(socket->readAll());
                    if (silent)
                        return;
                    const bool latest = requests.last().startsWith("GET /latest ");
                    const QByteArray body = !latest ? (served.isEmpty() ? installer : served) : answer.isEmpty() ? describe() : answer;
                    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        listen(QHostAddress::LocalHost);
    }
    QString address() const { return QString("http://127.0.0.1:%1").arg(serverPort()); }
    Updater::Source source() const { return { address() + "/latest", address() }; }
    int downloads() const { return int(std::count_if(requests.begin(), requests.end(), [](const QByteArray &r) { return r.contains("/download/"); })); }

    QByteArray describe() const
    {
        const QString name = Release::installerName(version);
        const QString digest = "sha256:" + QCryptographicHash::hash(installer, QCryptographicHash::Sha256).toHex();
        const QJsonObject asset{ { "name", name }, { "size", int(installer.size()) }, { "digest", digest },
                                 { "browser_download_url", address() + "/releases/download/v" + version + "/" + name } };
        return QJsonDocument(QJsonObject{ { "tag_name", "v" + version }, { "assets", QJsonArray{ asset } } }).toJson();
    }
};

constexpr Updater::Intervals kQuick{ 50, 50, 1500 }; // the "day" has 1.5 seconds
constexpr int kSlowMs = 40000; // GitHub's Macs take seconds to find out that nobody listens on a port

} // namespace

class TestUpdater : public QObject
{
    Q_OBJECT

private slots:
    // What the user was promised.
    void nothingIsAskedWhileTheSettingIsOff()
    {
        GitHub github;
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        QSignalSpy checked(&updater, &Updater::checked);
        updater.start(false, QDateTime(), QString());
        QTest::qWait(2500);
        QCOMPARE(github.requests.size(), 0);
        QCOMPARE(checked.count(), 0);
        QCOMPARE(updater.state(), Updater::Idle);

        // Turned off again, it stops as well.
        updater.setAutomatic(true);
        QTRY_COMPARE(updater.state(), Updater::Available);
        QCOMPARE(github.requests.size(), 1);
        updater.setAutomatic(false);
        QTest::qWait(2500);
        QCOMPARE(github.requests.size(), 1);
    }

    void aClickAsksOnce()
    {
        GitHub github;
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        QSignalSpy announced(&updater, &Updater::announce);
        updater.start(false, QDateTime(), QString());
        updater.check();
        updater.check(); // while the first is running
        QCOMPARE(updater.state(), Updater::Checking);
        QTRY_COMPARE(updater.state(), Updater::Available);
        QCOMPARE(updater.release().version, QString("0.2.0"));
        QCOMPARE(github.requests.size(), 1);
        QCOMPARE(announced.count(), 0); // the user is looking at it
        // Nothing about the user or the PC.
        const QByteArray request = github.requests[0].toLower();
        QVERIFY(request.contains("user-agent: floofy\r\n"));
        QVERIFY(request.contains("accept-language: en\r\n"));
        QVERIFY(!request.contains("0.1.9"));
        QVERIFY(!request.contains("cookie"));
    }

    void byItselfItAsksOnceADay()
    {
        GitHub github;
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        QSignalSpy announced(&updater, &Updater::announce);
        QSignalSpy checked(&updater, &Updater::checked);
        updater.start(true, QDateTime(), QString());
        QCOMPARE(github.requests.size(), 0); // not in the middle of the start
        QTRY_COMPARE(announced.count(), 1);
        QCOMPARE(announced[0][0].toString(), QString("0.2.0"));
        QTest::qWait(800);
        QCOMPARE(github.requests.size(), 1);
        QTRY_COMPARE(github.requests.size(), 2); // the next day
        QCOMPARE(checked.count(), 2);
        QTest::qWait(200);
        QCOMPARE(announced.count(), 1);  // it was told already
        QCOMPARE(github.downloads(), 0); // that takes a click

        github.version = "0.3.0";
        QTRY_COMPARE(announced.count(), 2);
        QCOMPARE(announced[1][0].toString(), QString("0.3.0"));
    }

    void aRestartIsNoReasonToAskAgain()
    {
        GitHub github;
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        QSignalSpy announced(&updater, &Updater::announce);
        updater.start(true, QDateTime::currentDateTimeUtc(), "0.2.0");
        QTest::qWait(800);
        QCOMPARE(github.requests.size(), 0);
        QTRY_COMPARE(updater.state(), Updater::Available);
        QCOMPARE(announced.count(), 0); // announced before the restart

        // A last check in the future was made with a wrong clock.
        Updater other("0.1.9", folder.path(), github.source(), kQuick);
        other.start(true, QDateTime::currentDateTimeUtc().addYears(1), QString());
        QTRY_COMPARE(other.state(), Updater::Available);
    }

    void theSameOrAnOlderVersionIsNoUpdate()
    {
        GitHub github;
        QTemporaryDir folder;
        for (const char *version : { "0.2.0", "0.10.0" }) {
            Updater updater(version, folder.path(), github.source(), kQuick);
            updater.check();
            QTRY_COMPARE(updater.state(), Updater::UpToDate);
            updater.download();
            QCOMPARE(updater.state(), Updater::UpToDate);
        }
        // A development build has no version to compare.
        github.requests.clear();
        Updater development("", folder.path(), github.source(), kQuick);
        development.start(true, QDateTime(), QString());
        development.check();
        QTest::qWait(300);
        QCOMPARE(github.requests.size(), 0);
    }

    void theInstallerIsDownloadedAndChecked()
    {
        GitHub github;
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        QSignalSpy downloaded(&updater, &Updater::downloaded);
        updater.check();
        QTRY_COMPARE(updater.state(), Updater::Available);
        updater.download();
        QCOMPARE(updater.state(), Updater::Downloading);
        QTRY_COMPARE(downloaded.count(), 1);
        QCOMPARE(updater.state(), Updater::Downloaded);
        QCOMPARE(updater.percent(), 100);
        const QString path = downloaded[0][0].toString();
        QCOMPARE(path, folder.filePath("Floofy-Setup-v0.2.0.exe"));
        QVERIFY(isInstallerOf(updater.release(), path));
        // Not in the middle of an installation.
        updater.check();
        updater.download();
        QCOMPARE(updater.state(), Updater::Downloaded);

        // The user said no to Windows.
        updater.giveBack();
        QCOMPARE(updater.state(), Updater::Available);
        QVERIFY(!QFile::exists(path));
        updater.download();
        QTRY_COMPARE(downloaded.count(), 2);

        // The next start tidies up.
        Updater next("0.2.0", folder.path(), github.source(), kQuick);
        QVERIFY(!QFile::exists(path));
    }

    void anotherFileIsNotRun_data()
    {
        QTest::addColumn<QByteArray>("served");
        QTest::newRow("changed") << QByteArray(299999, 'x') + 'y';
        QTest::newRow("too short") << QByteArray(1000, 'x');
        QTest::newRow("too long") << QByteArray(300001, 'x');
    }
    void anotherFileIsNotRun()
    {
        QFETCH(QByteArray, served);
        GitHub github;
        github.served = served;
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        QSignalSpy downloaded(&updater, &Updater::downloaded);
        updater.check();
        QTRY_COMPARE(updater.state(), Updater::Available);
        updater.download();
        QTRY_COMPARE(updater.problem(), Updater::BadDownload);
        QCOMPARE(updater.state(), Updater::Available); // it can be tried again
        QCOMPARE(downloaded.count(), 0);
        QVERIFY(QDir(folder.path()).isEmpty());
    }

    void withoutInternetOnlyAClickIsAnswered()
    {
        quint16 port = 0;
        Updater::Source source;
        {
            GitHub gone;
            port = gone.serverPort();
            source = gone.source();
        }
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), source, kQuick);
        QSignalSpy changed(&updater, &Updater::changed);
        QSignalSpy checked(&updater, &Updater::checked);
        updater.start(true, QDateTime(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(checked.count() >= 2, kSlowMs);
        QTest::qWait(500);
        QCOMPARE(changed.count(), 0); // nobody hears of it
        updater.setAutomatic(false);
        QTRY_COMPARE_WITH_TIMEOUT((updater.check(), updater.state()), Updater::Checking, kSlowMs);
        QTRY_COMPARE_WITH_TIMEOUT(updater.problem(), Updater::Unreachable, kSlowMs);
        QCOMPARE(updater.state(), Updater::Idle);
    }

    void aStrangeAnswerIsNoUpdate()
    {
        GitHub github;
        github.answer = "<html>Sign in to this WiFi</html>";
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        updater.check();
        QTRY_COMPARE(updater.problem(), Updater::BadAnswer);
        QCOMPARE(updater.state(), Updater::Idle);
        github.answer.clear();
        updater.check();
        QTRY_COMPARE(updater.state(), Updater::Available);
        QCOMPARE(updater.problem(), Updater::None);
        github.answer = QByteArray(3 * 1024 * 1024, ' ');
        updater.check();
        QTRY_VERIFY(updater.problem() != Updater::None);
        QCOMPARE(updater.state(), Updater::Available); // as before the click
    }

    void aDownloadCanBeCancelled()
    {
        GitHub github;
        QTemporaryDir folder;
        Updater updater("0.1.9", folder.path(), github.source(), kQuick);
        QSignalSpy downloaded(&updater, &Updater::downloaded);
        updater.check();
        QTRY_COMPARE(updater.state(), Updater::Available);
        github.silent = true;
        updater.download();
        QTRY_COMPARE(github.downloads(), 1);
        updater.cancelDownload();
        QCOMPARE(updater.state(), Updater::Available);
        QCOMPARE(updater.problem(), Updater::None);
        QTest::qWait(200);
        QCOMPARE(downloaded.count(), 0);
        QVERIFY(QDir(folder.path()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestUpdater)
#include "tst_updater.moc"
