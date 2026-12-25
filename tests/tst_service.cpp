#include <QtTest>

#include "net/MasterHub.h"
#include "net/ViewClient.h"
#include "platform/win/ServiceNames.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QSettings>
#include <QTcpServer>
#include <QTemporaryDir>

using namespace floofy;

// The service's helper as a process of its own, like the service runs it but with this user's
// rights and settings from a file. Sends it no input: that would move the real cursor.
class TestService : public QObject
{
    Q_OBJECT

private:
    const SecretKey m_key = deriveKey("service test");
    QTemporaryDir m_folder;
    QProcess m_helper;
    quint16 m_port = 0;

    // Connects like Floofy does, trying again until the helper is up.
    static bool attach(QLocalSocket &socket)
    {
        return QTest::qWaitFor([&socket] {
            if (socket.state() == QLocalSocket::UnconnectedState)
                socket.connectToServer(ServiceNames::kSocket);
            return socket.state() == QLocalSocket::ConnectedState;
        });
    }

    // The last status the helper reported on this socket.
    static QJsonObject lastStatus(QLocalSocket &socket, QJsonObject &last)
    {
        while (socket.canReadLine())
            last = QJsonDocument::fromJson(socket.readLine()).object();
        return last;
    }

private slots:
    void init()
    {
        {
            QLocalSocket other;
            other.connectToServer(ServiceNames::kSocket);
            if (other.waitForConnected(100))
                QSKIP("The Floofy service is running on this PC");
        }
        {
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::AnyIPv4));
            m_port = probe.serverPort();
        }
        QSettings settings(m_folder.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("listenPort", m_port);
        settings.setValue("slaveKey", "service test");
        settings.sync();
        m_helper.start(QCoreApplication::applicationDirPath() + "/FloofyService.exe",
                       { "--helper", m_folder.filePath("settings.ini") });
        QVERIFY(m_helper.waitForStarted());
    }

    void cleanup()
    {
        m_helper.kill();
        m_helper.waitForFinished();
    }

    void theMasterConnectsAndFloofyIsTold()
    {
        QLocalSocket floofy;
        QVERIFY(attach(floofy));
        QJsonObject status;
        QTRY_VERIFY(lastStatus(floofy, status)["listening"].toBool());
        QCOMPARE(status["master"].toString(), QString());

        OutQueue queue;
        MasterHub hub(&queue);
        SlaveStatus slave;
        connect(&hub, &MasterHub::statusChanged, this, [&slave](int, const SlaveStatus &s) { slave = s; });
        hub.setSlaves({ SlaveConfig{ 1, "127.0.0.1", m_port, m_key } });
        QTRY_COMPARE(slave.state, SlaveStatus::Connected);
        QTRY_VERIFY(slave.udpOk);
        QCOMPARE(slave.bulkPort, quint16(m_port + kBulkPortOffset));
        QVERIFY(slave.screen.width() > 0);
        QTRY_COMPARE(lastStatus(floofy, status)["master"].toString(), QString("127.0.0.1"));

        // Paused while Floofy is the master or not running; then the port is free.
        floofy.write("pause\n");
        QTRY_COMPARE(slave.state, SlaveStatus::Connecting);
        QTRY_VERIFY(!lastStatus(floofy, status)["listening"].toBool());
        QCOMPARE(status["master"].toString(), QString());
        QTest::qWait(1500);
        QCOMPARE(slave.state, SlaveStatus::Connecting);

        // Anything else is ignored, and whoever sends an endless line is thrown out.
        QLocalSocket stranger;
        QVERIFY(attach(stranger));
        stranger.write("key 65\nresume now\n");
        stranger.write(QByteArray(1000, 'x'));
        QTRY_COMPARE(stranger.state(), QLocalSocket::UnconnectedState);
        QVERIFY(!lastStatus(floofy, status)["listening"].toBool());

        floofy.write("resume\n");
        QTRY_COMPARE_WITH_TIMEOUT(slave.state, SlaveStatus::Connected, 10000);
    }

    // The real screen of this PC, captured and encoded by the helper.
    void theMasterSeesTheScreen()
    {
        QLocalSocket floofy;
        QVERIFY(attach(floofy));
        QJsonObject status;
        QTRY_VERIFY(lastStatus(floofy, status)["listening"].toBool());
        QCOMPARE(status["viewing"].toBool(), false);

        OutQueue queue;
        MasterHub hub(&queue);
        hub.setSlaves({ SlaveConfig{ 1, "127.0.0.1", m_port, m_key } });
        QTRY_COMPARE(lastStatus(floofy, status)["master"].toString(), QString("127.0.0.1"));

        ViewClient view;
        QSignalSpy states(&view, &ViewClient::stateChanged);
        QList<VideoFrame> frames;
        connect(&view, &ViewClient::frame, this, [&](const VideoFrame &frame) {
            frames.append(frame);
            view.next(false);
        });
        view.connectTo("127.0.0.1", m_port, m_key);
        QTRY_VERIFY(states.count() > 0);
        QTRY_VERIFY(lastStatus(floofy, status)["viewing"].toBool()); // for the tray icon
        const auto state = states[0][0].value<ScreenState>();
        if (state.status != ScreenStatus::Showing)
            QSKIP("The screen is locked or off");
        QVERIFY(state.width > 0 && state.height > 0);
        // After the first picture the same one comes a few more times, even if nothing moves.
        QTRY_VERIFY(frames.size() >= 4);
        QCOMPARE(frames[0].keyFrame, true);
        QCOMPARE(frames[1].keyFrame, false);
        QVERIFY(frames[0].data.startsWith(QByteArray("\0\0\0\1", 4)) || frames[0].data.startsWith(QByteArray("\0\0\1", 3)));

        // A key frame comes at once, also from a screen that does not change.
        frames.clear();
        view.next(true);
        QTRY_VERIFY(std::any_of(frames.cbegin(), frames.cend(), [](const VideoFrame &frame) { return frame.keyFrame; }));

        view.stop();
        QTRY_VERIFY(!lastStatus(floofy, status)["viewing"].toBool());
        QCOMPARE(status["master"].toString(), QString("127.0.0.1"));
    }

    // Floofy says goodbye and is gone in the same moment when the user quits it.
    void quittingFloofyStopsTheHelper()
    {
        {
            QLocalSocket floofy;
            QVERIFY(attach(floofy));
            QJsonObject status;
            QTRY_VERIFY(lastStatus(floofy, status)["listening"].toBool());
            floofy.write("pause\n");
            QVERIFY(floofy.waitForBytesWritten(500));
            floofy.abort();
        }
        QLocalSocket floofy;
        QJsonObject status;
        QTest::qWait(300);
        QVERIFY(attach(floofy));
        QTRY_VERIFY(lastStatus(floofy, status).contains("listening"));
        QVERIFY(!status["listening"].toBool());
    }

    // The port may still be taken for a moment, by the Floofy that has just turned the service on.
    void aTakenPortIsTriedAgain()
    {
        m_helper.kill();
        QVERIFY(m_helper.waitForFinished());
        QTcpServer other;
        QVERIFY(other.listen(QHostAddress::AnyIPv4, m_port));
        m_helper.start();
        QVERIFY(m_helper.waitForStarted());

        QLocalSocket floofy;
        QVERIFY(attach(floofy));
        QJsonObject status;
        QTRY_VERIFY(!lastStatus(floofy, status)["error"].toString().isEmpty());
        other.close();
        QTRY_VERIFY(lastStatus(floofy, status)["listening"].toBool());
        QCOMPARE(status["error"].toString(), QString());
    }
};

QTEST_GUILESS_MAIN(TestService)
#include "tst_service.moc"
