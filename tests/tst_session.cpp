#include <QtTest>

#include "net/MasterHub.h"
#include "net/SlaveSession.h"
#include "transfer/BulkHub.h"

#include <QCryptographicHash>
#include <QImage>
#include <QTemporaryDir>

using namespace floofy;

namespace {

// A slave listening on a free localhost port, with a spy on everything it emits.
struct Slave
{
    SlaveSession session;
    QSignalSpy enter{ &session, &SlaveSession::enter };
    QSignalSpy move{ &session, &SlaveSession::move };
    QSignalSpy button{ &session, &SlaveSession::button };
    QSignalSpy wheel{ &session, &SlaveSession::wheel };
    QSignalSpy key{ &session, &SlaveSession::key };
    QSignalSpy leave{ &session, &SlaveSession::leave };
    QSignalSpy master{ &session, &SlaveSession::masterChanged };

    explicit Slave(const SecretKey &key, const QSize &screen = QSize(1920, 1080)) { session.listen(0, key, screen); }

    SlaveConfig config(int id, const SecretKey &key) const { return { id, "127.0.0.1", session.port(), key }; }
};

// A master hub that remembers the latest status of each slave and every test result.
struct Master
{
    OutQueue queue;
    QHash<int, SlaveStatus> status;
    QList<TestResult> tests;
    MasterHub hub{ &queue };
    QSignalSpy connected{ &hub, &MasterHub::connectedChanged };

    Master()
    {
        QObject::connect(&hub, &MasterHub::statusChanged, &hub,
                         [this](int id, const SlaveStatus &s) { status[id] = s; });
        QObject::connect(&hub, &MasterHub::testFinished, &hub,
                         [this](int, const TestResult &result) { tests.append(result); });
    }

    void send(OutEvent event)
    {
        queue.push(event);
        hub.flush();
    }
};

OutEvent outEvent(OutEvent::Type type, int target, int x = 0, int y = 0)
{
    OutEvent e;
    e.type = type;
    e.target = target;
    e.x = x;
    e.y = y;
    return e;
}

// The same PCs with their bulk side (clipboard and files) attached.
struct BulkSlave : Slave
{
    BulkHub bulk;
    QSignalSpy clipboard{ &bulk, &BulkHub::clipboardReceived };
    QSignalSpy incoming{ &bulk, &BulkHub::incomingStarted };
    QSignalSpy finished{ &bulk, &BulkHub::transferFinished };
    QSignalSpy ready{ &bulk, &BulkHub::peerReadyChanged };

    BulkSlave(const SecretKey &key, const QString &receiveFolder)
        : Slave(key)
    {
        session.setBulkThread(QThread::currentThread());
        QObject::connect(&session, &SlaveSession::bulkLinkReady, &bulk, &BulkHub::adoptLink);
        bulk.setReceiveFolder(receiveFolder);
    }
};

struct BulkMaster : Master
{
    BulkHub bulk;
    QSignalSpy clipboard{ &bulk, &BulkHub::clipboardReceived };
    QSignalSpy incoming{ &bulk, &BulkHub::incomingStarted };
    QSignalSpy finished{ &bulk, &BulkHub::transferFinished };
    QSignalSpy ready{ &bulk, &BulkHub::peerReadyChanged };

    // Connects control and bulk to the slave and waits until both are up.
    bool attach(const QList<SlaveConfig> &configs)
    {
        hub.setSlaves(configs);
        for (const SlaveConfig &config : configs) {
            if (!QTest::qWaitFor([&] { return status[config.id].state == SlaveStatus::Connected; }))
                return false;
            bulk.connectPeer(config.id, config.address, config.port, config.key);
        }
        return QTest::qWaitFor([&] { return ready.count() == configs.size(); });
    }
};

QByteArray fileDigest(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(&file);
    return hash.result();
}

// Writes a file of the given size with content that differs from byte to byte.
QString makeFile(const QString &path, int size)
{
    QByteArray content(size, Qt::Uninitialized);
    quint32 state = 12345;
    for (int i = 0; i < size; ++i) {
        state = state * 1664525u + 1013904223u;
        content[i] = char(state >> 24);
    }
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(content);
    return path;
}

} // namespace

class TestSession : public QObject
{
    Q_OBJECT

private:
    const SecretKey m_key = deriveKey("session test");
    const SecretKey m_otherKey = deriveKey("some other passphrase");

private slots:
    void connectsAndMeasures()
    {
        Slave slave(m_key, QSize(2560, 1440));
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });

        QTRY_COMPARE(master.status[1].state, SlaveStatus::Connected);
        QTRY_VERIFY(master.status[1].udpOk);
        QTRY_VERIFY(master.status[1].rttMs > 0);
        QCOMPARE(master.status[1].error, ConnectError::None);
        QCOMPARE(master.status[1].screen, QSize(2560, 1440));
        QVERIFY(!master.status[1].name.isEmpty());
        QCOMPARE(master.connected.count(), 1);
        QCOMPARE(slave.master.count(), 1);
        QCOMPARE(slave.master[0][0].toBool(), true);
        QCOMPARE(slave.master[0][1].toString(), QString("127.0.0.1"));

        // The slave reports a changed screen size.
        slave.session.setScreen(QSize(1280, 720));
        QTRY_COMPARE(master.status[1].screen, QSize(1280, 720));
    }

    void inputReachesOnlyTheSlaveItIsMeantFor()
    {
        Slave first(m_key);
        Slave second(m_key);
        Master master;
        master.hub.setSlaves({ first.config(1, m_key), second.config(2, m_key) });
        QTRY_COMPARE(master.status[1].state, SlaveStatus::Connected);
        QTRY_COMPARE(master.status[2].state, SlaveStatus::Connected);

        // A move before Enter is not applied.
        master.send(outEvent(OutEvent::Move, 1, 1, 2));
        QTest::qWait(50);
        QCOMPARE(first.move.count(), 0);

        master.send(outEvent(OutEvent::Enter, 1, 100, 200));
        QTRY_COMPARE(first.enter.count(), 1);
        QCOMPARE(first.enter[0][0].toInt(), 100);
        QCOMPARE(first.enter[0][1].toInt(), 200);

        master.send(outEvent(OutEvent::Move, 1, 110, 210)); // over UDP
        QTRY_VERIFY(first.move.count() >= 1);
        QCOMPARE(first.move[0][0].toInt(), 110);
        QCOMPARE(first.move[0][1].toInt(), 210);
        // The last position is sent once more shortly after the mouse stops, in case it was lost.
        QTRY_COMPARE(first.move.count(), 2);
        QCOMPARE(first.move[1][0].toInt(), 110);
        QCOMPARE(first.move[1][1].toInt(), 210);

        OutEvent click = outEvent(OutEvent::Button, 1, 111, 211);
        click.button = Button::Left;
        click.down = true;
        master.send(click);
        QTRY_COMPARE(first.button.count(), 1);
        QCOMPARE(first.button[0][0].toInt(), int(Button::Left));
        QCOMPARE(first.button[0][1].toBool(), true);
        QCOMPARE(first.button[0][2].toInt(), 111);
        QCOMPARE(first.button[0][3].toInt(), 211);

        OutEvent wheel = outEvent(OutEvent::Wheel, 1, 111, 211);
        wheel.delta = -120;
        wheel.horizontal = true;
        master.send(wheel);
        QTRY_COMPARE(first.wheel.count(), 1);
        QCOMPARE(first.wheel[0][0].toInt(), -120);
        QCOMPARE(first.wheel[0][1].toBool(), true);

        OutEvent key = outEvent(OutEvent::Key, 1);
        key.scan = 0x1E;
        key.vk = 0x41;
        key.down = true;
        key.extended = true;
        master.send(key);
        QTRY_COMPARE(first.key.count(), 1);
        QCOMPARE(first.key[0][0].toInt(), 0x1E);
        QCOMPARE(first.key[0][1].toInt(), 0x41);
        QCOMPARE(first.key[0][2].toBool(), true);
        QCOMPARE(first.key[0][3].toBool(), true);

        master.send(outEvent(OutEvent::Leave, 1));
        QTRY_COMPARE(first.leave.count(), 1);

        // After Leave, moves and keys are ignored again.
        master.send(outEvent(OutEvent::Move, 1, 5, 5));
        master.send(key);
        QTest::qWait(50);
        QCOMPARE(first.move.count(), 2);
        QCOMPARE(first.key.count(), 1);

        // The other slave saw none of it, and gets its own.
        QCOMPARE(second.enter.count(), 0);
        QCOMPARE(second.move.count(), 0);
        QCOMPARE(second.key.count(), 0);
        master.send(outEvent(OutEvent::Enter, 2, 7, 8));
        QTRY_COMPARE(second.enter.count(), 1);
        QCOMPARE(first.enter.count(), 1);
    }

    void aWrongKeyIsReported()
    {
        Slave slave(m_key);
        Master master;
        master.hub.setSlaves({ slave.config(1, m_otherKey) });

        QTRY_COMPARE(master.status[1].error, ConnectError::KeyMismatch);
        QVERIFY(master.status[1].state != SlaveStatus::Connected);
        QCOMPARE(slave.master.count(), 0);
        QCOMPARE(master.connected.count(), 0);
    }

    void theTestButtonReportsWhatItFinds()
    {
        Slave slave(m_key);
        Master master;

        master.hub.test(1, slave.config(1, m_key));
        QTRY_COMPARE(master.tests.size(), 1);
        QCOMPARE(master.tests[0].error, ConnectError::None);
        QVERIFY(master.tests[0].udpOk);
        QVERIFY(master.tests[0].rttMs > 0);
        QCOMPARE(slave.master.count(), 0); // a test never becomes the master

        master.hub.test(2, slave.config(1, m_otherKey));
        QTRY_COMPARE(master.tests.size(), 2);
        QCOMPARE(master.tests[1].error, ConnectError::KeyMismatch);

        const SlaveConfig gone = slave.config(1, m_key);
        slave.session.stop();
        master.hub.test(3, gone);
        QTRY_COMPARE_WITH_TIMEOUT(master.tests.size(), 3, 8000);
        QVERIFY(master.tests[2].error == ConnectError::Refused || master.tests[2].error == ConnectError::NoAnswer);
    }

    void aTestDoesNotDisturbTheLiveConnection()
    {
        Slave slave(m_key);
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });
        QTRY_COMPARE(master.status[1].state, SlaveStatus::Connected);
        master.send(outEvent(OutEvent::Enter, 1, 1, 1));
        QTRY_COMPARE(slave.enter.count(), 1);

        master.hub.test(1, slave.config(1, m_key));
        QTRY_COMPARE(master.tests.size(), 1);
        QCOMPARE(master.tests[0].error, ConnectError::None);
        QVERIFY(master.tests[0].udpOk);

        QCOMPARE(slave.master.count(), 1);
        QCOMPARE(slave.leave.count(), 0);
        QCOMPARE(master.status[1].state, SlaveStatus::Connected);
        master.send(outEvent(OutEvent::Move, 1, 9, 9));
        QTRY_VERIFY(slave.move.count() >= 1);
    }

    void aLostSlaveIsNoticedAndReconnected()
    {
        Slave slave(m_key);
        Master master;
        const SlaveConfig config = slave.config(1, m_key);
        master.hub.setSlaves({ config });
        QTRY_COMPARE(master.status[1].state, SlaveStatus::Connected);

        slave.session.stop();
        QTRY_COMPARE(master.status[1].state, SlaveStatus::Connecting);
        QCOMPARE(master.status[1].error, ConnectError::Lost);
        QCOMPARE(master.connected.count(), 2);
        QCOMPARE(master.connected[1][1].toBool(), false);

        slave.session.listen(config.port, m_key, QSize(1920, 1080));
        QTRY_COMPARE_WITH_TIMEOUT(master.status[1].state, SlaveStatus::Connected, 10000);
    }

    void aLostMasterReleasesTheSlave()
    {
        Slave slave(m_key);
        {
            Master master;
            master.hub.setSlaves({ slave.config(1, m_key) });
            QTRY_COMPARE(master.status[1].state, SlaveStatus::Connected);
            master.send(outEvent(OutEvent::Enter, 1, 1, 1));
            QTRY_COMPARE(slave.enter.count(), 1);
        }
        QTRY_COMPARE(slave.master.count(), 2);
        QCOMPARE(slave.master[1][0].toBool(), false);
        QCOMPARE(slave.leave.count(), 1);
    }

    void removingASlaveDisconnectsFromIt()
    {
        Slave slave(m_key);
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });
        QTRY_COMPARE(master.status[1].state, SlaveStatus::Connected);

        master.hub.setSlaves({});
        QCOMPARE(master.status[1].state, SlaveStatus::Off);
        QCOMPARE(master.connected.count(), 2);
        QTRY_COMPARE(slave.master.count(), 2);
    }

    void theClipboardReachesEveryPc()
    {
        QTemporaryDir folder;
        BulkSlave first(m_key, folder.path());
        BulkSlave second(m_key, folder.path());
        BulkMaster master;
        QVERIFY(master.attach({ first.config(1, m_key), second.config(2, m_key) }));
        QTRY_COMPARE(first.ready.count(), 1);
        QTRY_COMPARE(second.ready.count(), 1);

        // Copied on the master: both slaves get it.
        master.bulk.sendClipboardText(QString::fromUtf8("çay ve kahve"));
        QTRY_COMPARE(first.clipboard.count(), 1);
        QTRY_COMPARE(second.clipboard.count(), 1);
        QCOMPARE(first.clipboard[0][0].toString(), QString::fromUtf8("çay ve kahve"));
        QCOMPARE(second.clipboard[0][0].toString(), QString::fromUtf8("çay ve kahve"));

        // Windows reports one copy several times; the same content is sent once.
        master.bulk.sendClipboardText(QString::fromUtf8("çay ve kahve"));
        QTest::qWait(100);
        QCOMPARE(first.clipboard.count(), 1);

        // Copied on a slave: the master gets it and passes it on to the other slave only.
        first.bulk.sendClipboardText("from the first slave");
        QTRY_COMPARE(master.clipboard.count(), 1);
        QCOMPARE(master.clipboard[0][0].toString(), QString("from the first slave"));
        QTRY_COMPARE(second.clipboard.count(), 2);
        QCOMPARE(second.clipboard[1][0].toString(), QString("from the first slave"));
        QTest::qWait(100);
        QCOMPARE(first.clipboard.count(), 1);

        // A picture arrives pixel for pixel.
        QImage image(64, 48, QImage::Format_ARGB32);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                image.setPixel(x, y, qRgba(x * 4, y * 5, x + y, 255));
        }
        master.bulk.sendClipboardImage(image);
        QTRY_COMPARE(first.clipboard.count(), 2);
        const QImage received = qvariant_cast<QImage>(first.clipboard[1][1]);
        QCOMPARE(received.size(), image.size());
        QCOMPARE(received.convertToFormat(QImage::Format_ARGB32), image);
        QVERIFY(first.clipboard[1][0].toString().isEmpty());
    }

    void filesArriveIntactInBothDirections()
    {
        QTemporaryDir source;
        QTemporaryDir slaveFolder;
        QTemporaryDir masterFolder;
        const QString path = makeFile(source.filePath("report.bin"), 3 * 1024 * 1024 + 123);

        BulkSlave slave(m_key, slaveFolder.path());
        BulkMaster master;
        master.bulk.setReceiveFolder(masterFolder.path());
        QVERIFY(master.attach({ slave.config(1, m_key) }));

        // Master to slave.
        master.bulk.sendFile(1, 1, path);
        QTRY_COMPARE(master.finished.count(), 1);
        QCOMPARE(master.finished[0][0].toInt(), 1);
        QCOMPARE(master.finished[0][1].toBool(), true);
        QTRY_COMPARE(slave.finished.count(), 1);
        QCOMPARE(slave.finished[0][1].toBool(), true);
        QCOMPARE(slave.incoming.count(), 1);
        QCOMPARE(slave.incoming[0][2].toString(), QString("report.bin"));
        QCOMPARE(slave.incoming[0][3].toLongLong(), QFileInfo(path).size());
        const QString saved = slave.finished[0][2].toString();
        QCOMPARE(saved, slaveFolder.filePath("report.bin"));
        QCOMPARE(fileDigest(saved), fileDigest(path));
        QVERIFY(!QFile::exists(saved + ".part"));

        // The same name again does not overwrite the first copy.
        master.bulk.sendFile(2, 1, path);
        QTRY_COMPARE(slave.finished.count(), 2);
        QCOMPARE(slave.finished[1][2].toString(), slaveFolder.filePath("report (1).bin"));
        QCOMPARE(fileDigest(slaveFolder.filePath("report (1).bin")), fileDigest(path));

        // Slave to master.
        slave.bulk.sendFile(1, BulkHub::kMasterPeer, path);
        QTRY_COMPARE(master.finished.count(), 3); // two sent, one received
        QCOMPARE(master.finished[2][1].toBool(), true);
        QCOMPARE(fileDigest(masterFolder.filePath("report.bin")), fileDigest(path));
        QTRY_COMPARE(slave.finished.count(), 3);
        QCOMPARE(slave.finished[2][1].toBool(), true);

        // A file that cannot be read, and a PC that is not connected.
        master.bulk.sendFile(3, 1, source.filePath("missing.bin"));
        QTRY_COMPARE(master.finished.count(), 4);
        QCOMPARE(master.finished[3][1].toBool(), false);
        master.bulk.sendFile(4, 99, path);
        QTRY_COMPARE(master.finished.count(), 5);
        QCOMPARE(master.finished[4][1].toBool(), false);
    }

    void aTransferCanBeCancelledFromEitherSide()
    {
        QTemporaryDir source;
        QTemporaryDir slaveFolder;
        const QString path = makeFile(source.filePath("big.bin"), 48 * 1024 * 1024);

        BulkSlave slave(m_key, slaveFolder.path());
        BulkMaster master;
        QVERIFY(master.attach({ slave.config(1, m_key) }));

        // The sender cancels as soon as the transfer is under way.
        bool cancelled = false;
        QObject::connect(&master.bulk, &BulkHub::transferProgress, &master.bulk, [&](int id) {
            if (id == 1 && !cancelled) {
                cancelled = true;
                master.bulk.cancelTransfer(1);
            }
        });
        master.bulk.sendFile(1, 1, path);
        QTRY_COMPARE(master.finished.count(), 1);
        QCOMPARE(master.finished[0][1].toBool(), false);
        QTRY_COMPARE(slave.finished.count(), 1);
        QCOMPARE(slave.finished[0][1].toBool(), false);
        QVERIFY(QDir(slaveFolder.path()).isEmpty()); // nothing half-written is left behind

        // The receiver cancels as soon as the file starts arriving.
        QObject::connect(&slave.bulk, &BulkHub::incomingStarted, &slave.bulk, [&](int id) {
            slave.bulk.cancelTransfer(id);
        });
        master.bulk.sendFile(2, 1, path);
        QTRY_COMPARE(slave.finished.count(), 2);
        QCOMPARE(slave.finished[1][1].toBool(), false);
        QTRY_COMPARE(master.finished.count(), 2);
        QCOMPARE(master.finished[1][0].toInt(), 2);
        QCOMPARE(master.finished[1][1].toBool(), false);
        QVERIFY(QDir(slaveFolder.path()).isEmpty());

        // The connection is still good for the next file.
        QObject::disconnect(&slave.bulk, &BulkHub::incomingStarted, &slave.bulk, nullptr);
        const QString small = makeFile(source.filePath("small.bin"), 1000);
        master.bulk.sendFile(3, 1, small);
        QTRY_COMPARE(slave.finished.count(), 3);
        QCOMPARE(slave.finished[2][1].toBool(), true);
        QCOMPARE(fileDigest(slaveFolder.filePath("small.bin")), fileDigest(small));
    }

    void losingTheConnectionFailsWhatWasInFlight()
    {
        QTemporaryDir source;
        QTemporaryDir slaveFolder;
        const QString path = makeFile(source.filePath("big.bin"), 48 * 1024 * 1024);

        BulkMaster master;
        {
            BulkSlave slave(m_key, slaveFolder.path());
            QVERIFY(master.attach({ slave.config(1, m_key) }));
            QObject::connect(&slave.bulk, &BulkHub::incomingStarted, &slave.bulk, [&] { slave.session.stop(); });
            master.bulk.sendFile(1, 1, path);
            QTRY_COMPARE(slave.incoming.count(), 1);
            master.bulk.disconnectPeer(1);
            QTRY_COMPARE(slave.finished.count(), 1);
            QCOMPARE(slave.finished[0][1].toBool(), false);
        }
        QTRY_COMPARE(master.finished.count(), 1);
        QCOMPARE(master.finished[0][1].toBool(), false);
        QVERIFY(QDir(slaveFolder.path()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestSession)
#include "tst_session.moc"
