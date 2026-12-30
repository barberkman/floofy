#include <QtTest>

#include "FolderTools.h"
#include "net/BulkListener.h"
#include "net/MasterHub.h"
#include "net/SlaveSession.h"
#include "net/ViewClient.h"
#include "net/ViewServer.h"
#include "sync/SyncPlan.h"
#include "transfer/BulkHub.h"

#include <QCryptographicHash>
#include <QDirIterator>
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

    explicit Slave(const SecretKey &key, const QSize &screen = QSize(1920, 1080), quint16 bulkPort = 0)
    {
        // Port 0 takes a free TCP port, but Windows may have reserved the same number for UDP.
        for (int attempt = 0; attempt < 1000 && session.port() == 0; ++attempt)
            session.listen(0, key, screen, bulkPort);
    }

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
struct BulkSide
{
    BulkHub bulk;
    BulkListener listener;

    explicit BulkSide(const SecretKey &key)
    {
        QObject::connect(&listener, &BulkListener::linkReady, &bulk, &BulkHub::adoptLink);
        listener.listen(0, bulkKey(key));
    }
};

// BulkSide comes first: the session tells the master the port it got.
struct BulkSlave : BulkSide, Slave
{
    QSignalSpy clipboard{ &bulk, &BulkHub::clipboardReceived };
    QSignalSpy incoming{ &bulk, &BulkHub::incomingStarted };
    QSignalSpy finished{ &bulk, &BulkHub::transferFinished };
    QSignalSpy ready{ &bulk, &BulkHub::peerReadyChanged };

    BulkSlave(const SecretKey &key, const QString &receiveFolder)
        : BulkSide(key)
        , Slave(key, QSize(1920, 1080), listener.port())
    {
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
            bulk.connectPeer(config.id, config.address, status[config.id].bulkPort, bulkKey(config.key));
        }
        return QTest::qWaitFor([&] { return ready.count() == configs.size(); });
    }
};

// A slave whose screen is a counter: every request is answered with the next number.
struct ViewSlave : Slave
{
    ViewServer view;
    QSignalSpy viewing{ &view, &ViewServer::viewingChanged };
    QList<bool> requests; // keyFrame of each
    QList<ViewRequest> wanted;
    bool answers = true;
    int frames = 0;

    explicit ViewSlave(const SecretKey &key)
        : Slave(key)
    {
        session.setVideoThread(QThread::currentThread());
        QObject::connect(&session, &SlaveSession::videoLinkReady, &view, &ViewServer::adopt);
        QObject::connect(&session, &SlaveSession::masterChanged, &view, [this](bool connected) {
            if (!connected)
                view.stop();
        });
        QObject::connect(&view, &ViewServer::viewRequested, &view, [this](const ViewRequest &request) { wanted.append(request); });
        QObject::connect(&view, &ViewServer::frameRequested, &view, [this](bool keyFrame) {
            requests.append(keyFrame);
            if (answers)
                send(keyFrame);
        });
    }

    void send(bool keyFrame) { view.sendFrame({ keyFrame, 1500, QByteArray::number(++frames) + QByteArray(100000, 'x') }); }
};

struct View
{
    ViewClient client;
    QSignalSpy connected{ &client, &ViewClient::connectedChanged };
    QSignalSpy states{ &client, &ViewClient::stateChanged };
    QSignalSpy cursors{ &client, &ViewClient::cursorChanged };
    QList<VideoFrame> frames;
    int goOnUntil = 0; // ask for more until that many have arrived

    View()
    {
        QObject::connect(&client, &ViewClient::frame, &client, [this](const VideoFrame &frame) {
            frames.append(frame);
            if (frames.size() < goOnUntil)
                client.next(false);
        });
    }
};

// The first thing either side sends, from a Floofy with that version; see Link::start().
QByteArray preface(int version)
{
    return QByteArray("FLFY") + char(version) + char(Channel::Control) + QByteArray(SecureChannel::kPublicKeySize, 'k');
}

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

// The same, anywhere below a folder.
QString makeFileIn(const QString &folder, const QString &relativePath, int size)
{
    const QString path = folder + "/" + relativePath;
    QDir().mkpath(QFileInfo(path).path());
    return makeFile(path, size);
}

qint64 modifiedMs(const QString &path)
{
    return QFileInfo(path).lastModified().toMSecsSinceEpoch();
}

// Files a sync pass left half-written.
QStringList partFiles(const QString &folder)
{
    QStringList found;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (path.endsWith(kSyncPartSuffix))
            found.append(path);
    }
    return found;
}

// Every sync status a hub reported, per pair.
struct SyncLog
{
    QHash<QString, QList<SyncStatus>> statuses;

    explicit SyncLog(BulkHub &bulk)
    {
        QObject::connect(&bulk, &BulkHub::syncStatusChanged, &bulk,
                         [this](const QString &pairId, const SyncStatus &status) { statuses[pairId].append(status); });
    }

    SyncStatus last(const QString &pairId) const { return statuses.value(pairId).value(statuses.value(pairId).size() - 1); }
    int count(const QString &pairId, SyncStatus::State state) const
    {
        int count = 0;
        for (const SyncStatus &status : statuses.value(pairId))
            count += status.state == state;
        return count;
    }
    // No pass is running and none has reported anything for a moment.
    bool comesToRest(const QString &pairId) const
    {
        qsizetype seen = -1;
        return QTest::qWaitFor([&] {
            const bool quiet = seen == statuses.value(pairId).size();
            seen = statuses.value(pairId).size();
            if (!quiet)
                QTest::qWait(300);
            return quiet && last(pairId).state >= SyncStatus::Held && last(pairId).state != SyncStatus::Copying;
        }, 20000);
    }
};

// A master that remembers the folders its slaves report, as the app does.
struct SyncMaster : BulkMaster
{
    SyncLog log{ bulk };
    QHash<QString, QString> slaveFolders;

    SyncMaster()
    {
        QObject::connect(&bulk, &BulkHub::syncPairsReceived, &bulk, [this](int, const QList<SyncPair> &pairs) {
            for (const SyncPair &pair : pairs)
                slaveFolders[pair.id] = pair.folder;
        });
    }

    void setPair(const SyncPair &pair)
    {
        bulk.setSyncPairs({ SyncPairConfig{ pair, 1, slaveFolders.value(pair.id) } });
    }
};

// A slave that takes the pairs the master defines and adds its own folder to each, as the app does.
struct SyncSlave : BulkSlave
{
    SyncLog log{ bulk };
    QHash<QString, QString> folders; // what this PC's user chose, per pair
    QList<SyncPair> defined;

    SyncSlave(const SecretKey &key, const QString &receiveFolder)
        : BulkSlave(key, receiveFolder)
    {
        QObject::connect(&bulk, &BulkHub::syncPairsReceived, &bulk, [this](int, const QList<SyncPair> &pairs) {
            defined = pairs;
            apply();
        });
    }

    void apply()
    {
        QList<SyncPairConfig> configs;
        for (SyncPair pair : std::as_const(defined)) {
            pair.folder = folders.value(pair.id);
            configs.append(SyncPairConfig{ pair, BulkHub::kMasterPeer });
        }
        bulk.setSyncPairs(configs);
    }
};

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

    // The last move is sent again after a moment. Not when control has just entered somewhere else.
    void anOldMoveDoesNotFollowEnter()
    {
        Slave slave(m_key);
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });
        QTRY_COMPARE(master.status[1].state, SlaveStatus::Connected);
        master.send(outEvent(OutEvent::Move, 1, 1, 2));
        master.send(outEvent(OutEvent::Enter, 1, 100, 200));
        QTRY_COMPARE(slave.enter.count(), 1);
        QTest::qWait(200);
        QCOMPARE(slave.move.count(), 0);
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

    // Whoever connects with another version is told which one runs here, before the connection ends.
    void aDifferentVersionIsAnsweredWithOurs()
    {
        Slave slave(m_key);
        for (int attempt = 0; attempt < 20; ++attempt) {
            QTcpSocket old;
            old.connectToHost("127.0.0.1", slave.session.port());
            // Without the event loop, so that all of it is there already when the slave first looks.
            QVERIFY(old.waitForConnected());
            old.write(preface(kProtocolVersion - 1));
            QVERIFY(old.waitForBytesWritten());
            QTRY_COMPARE(old.state(), QAbstractSocket::UnconnectedState);
            const QByteArray answer = old.readAll();
            QVERIFY2(answer.size() >= 5, qPrintable(QString("attempt %1: %2 bytes").arg(attempt).arg(answer.size())));
            QCOMPARE(quint8(answer[4]), kProtocolVersion);
        }
    }

    void theMasterLearnsWhichVersionIsOlder_data()
    {
        QTest::addColumn<int>("version");
        QTest::addColumn<ConnectError>("error");
        QTest::newRow("older slave") << kProtocolVersion - 1 << ConnectError::SlaveOlder;
        QTest::newRow("newer slave") << kProtocolVersion + 1 << ConnectError::SlaveNewer;
    }
    void theMasterLearnsWhichVersionIsOlder()
    {
        QFETCH(int, version);
        QFETCH(ConnectError, error);
        QTcpServer other;
        QVERIFY(other.listen(QHostAddress::LocalHost));
        connect(&other, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *socket = other.nextPendingConnection()) {
                socket->write(preface(version));
                socket->disconnectFromHost();
            }
        });
        const SlaveConfig config{ 1, "127.0.0.1", other.serverPort(), m_key };
        Master master;
        master.hub.setSlaves({ config });
        QTRY_COMPARE(master.status[1].error, error);
        QCOMPARE(master.status[1].state, SlaveStatus::Connecting); // it may be updated any time
        master.hub.test(1, config);
        QTRY_COMPARE(master.tests.size(), 1);
        QCOMPARE(master.tests[0].error, error);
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

        slave.session.listen(config.port, m_key, QSize(1920, 1080), 0);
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

    // Whoever holds the bulk key must not get control with it, and the other way round.
    void theBulkKeyAndTheMainKeyDoNotOpenEachOthersPort()
    {
        QTemporaryDir folder;
        BulkSlave slave(m_key, folder.path());

        Master master;
        master.hub.setSlaves({ slave.config(1, bulkKey(m_key)) });
        QTRY_COMPARE(master.status[1].error, ConnectError::KeyMismatch);
        QCOMPARE(slave.master.count(), 0);

        BulkHub bulk;
        QSignalSpy ready(&bulk, &BulkHub::peerReadyChanged);
        bulk.connectPeer(1, "127.0.0.1", slave.listener.port(), m_key);
        QTest::qWait(500);
        QCOMPARE(ready.count(), 0);
        QCOMPARE(slave.ready.count(), 0);

        // The right key on the wrong port gets no bulk connection either.
        bulk.connectPeer(1, "127.0.0.1", slave.session.port(), m_key);
        QTest::qWait(500);
        QCOMPARE(ready.count(), 0);
        bulk.connectPeer(1, "127.0.0.1", slave.listener.port(), bulkKey(m_key));
        QTRY_COMPARE(ready.count(), 1);
        QTRY_COMPARE(slave.ready.count(), 1);
    }

    void theScreenArrivesFrameByFrame()
    {
        ViewSlave slave(m_key);
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });
        QTRY_COMPARE(slave.master.count(), 1);

        View view;
        view.goOnUntil = 50;
        view.client.connectTo("127.0.0.1", slave.session.port(), m_key);
        QTRY_COMPARE(view.connected.count(), 1);
        QTRY_COMPARE(slave.viewing.count(), 1);
        QTRY_COMPARE(view.frames.size(), 51); // the one more was on its way already
        for (int i = 0; i < view.frames.size(); ++i) {
            QCOMPARE(view.frames[i].data.size(), QByteArray::number(i + 1).size() + 100000);
            QVERIFY(view.frames[i].data.startsWith(QByteArray::number(i + 1) + 'x'));
            QCOMPARE(view.frames[i].keyFrame, i == 0); // a new view starts with a key frame
            QCOMPARE(view.frames[i].ageUs, 1500u);
        }

        slave.view.sendState({ ScreenStatus::Showing, 10, 20, 2560, 1440 });
        slave.view.sendCursor({ true, 3, 4, "png" });
        QTRY_COMPARE(view.states.count(), 1);
        const auto state = view.states[0][0].value<ScreenState>();
        QCOMPARE(state.status, quint8(ScreenStatus::Showing));
        QCOMPARE(QRect(state.x, state.y, state.width, state.height), QRect(10, 20, 2560, 1440));
        QTRY_COMPARE(view.cursors.count(), 1);
        const auto cursor = view.cursors[0][0].value<CursorShape>();
        QCOMPARE(cursor.visible, true);
        QCOMPARE(QPoint(cursor.hotX, cursor.hotY), QPoint(3, 4));
        QCOMPARE(cursor.png, QByteArray("png"));
        QCOMPARE(master.status[1].state, SlaveStatus::Connected);
    }

    // However slow the network or the master is, no more than two frames are under way.
    void onlyTwoFramesAreAskedForAhead()
    {
        ViewSlave slave(m_key);
        slave.answers = false;
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });
        QTRY_COMPARE(slave.master.count(), 1);
        View view;
        view.client.connectTo("127.0.0.1", slave.session.port(), m_key);
        QTRY_COMPARE(slave.requests.size(), 2);
        QTest::qWait(200);
        QCOMPARE(slave.requests, QList<bool>({ true, false }));

        slave.send(true);
        QTRY_COMPARE(view.frames.size(), 1);
        QTest::qWait(100);
        QCOMPARE(slave.requests.size(), 2); // not before the master is done with it
        view.client.next(false);
        QTRY_COMPARE(slave.requests.size(), 3);

        // Paused, nothing is asked for; afterwards it catches up, with a key frame if one is due.
        view.client.setPaused(true);
        slave.send(false);
        slave.send(false);
        QTRY_COMPARE(view.frames.size(), 3);
        view.client.next(false);
        view.client.next(true);
        QTest::qWait(200);
        QCOMPARE(slave.requests.size(), 3);
        view.client.setPaused(false);
        QTRY_COMPARE(slave.requests.size(), 5);
        QCOMPARE(slave.requests.mid(3), QList<bool>({ true, false }));
    }

    void losingControlEndsTheView()
    {
        ViewSlave slave(m_key);
        Master master;
        const SlaveConfig config = slave.config(1, m_key);

        // Without a master in control there is no view, whoever asks.
        View view;
        view.client.connectTo("127.0.0.1", config.port, m_key);
        QTest::qWait(500);
        QCOMPARE(view.connected.count(), 0);

        // It keeps trying, so it is there as soon as the master is.
        master.hub.setSlaves({ config });
        QTRY_COMPARE(slave.master.count(), 1);
        QTRY_COMPARE(view.connected.count(), 1);
        QTRY_COMPARE(view.frames.size(), 2);

        master.hub.setSlaves({});
        QTRY_COMPARE(view.connected.count(), 2);
        QCOMPARE(view.connected[1][0].toBool(), false);
        QCOMPARE(slave.view.isViewing(), false);

        // Back again, it starts afresh.
        slave.requests.clear();
        master.hub.setSlaves({ config });
        QTRY_COMPARE_WITH_TIMEOUT(view.connected.count(), 3, 10000);
        QTRY_COMPARE(slave.requests.size(), 2);
        QCOMPARE(slave.requests[0], true);

        view.client.stop();
        QTRY_COMPARE(slave.view.isViewing(), false);
        QTest::qWait(1500);
        QCOMPARE(slave.view.isViewing(), false);
        QCOMPARE(master.status[1].state, SlaveStatus::Connected);
    }

    void theSlaveIsToldHowTheMasterWantsToSeeIt()
    {
        ViewSlave slave(m_key);
        Master master;
        const SlaveConfig config = slave.config(1, m_key);
        master.hub.setSlaves({ config });
        QTRY_COMPARE(slave.master.count(), 1);

        // Before the first picture, so the own screen does not flash up.
        View view;
        view.client.setView({ ViewMode::FitAlone, 1320, 1062, 125, 144 });
        QList<int> wantedAtFrame;
        connect(&slave.view, &ViewServer::frameRequested, this, [&] { wantedAtFrame.append(int(slave.wanted.size())); });
        view.client.connectTo("127.0.0.1", config.port, m_key);
        QTRY_VERIFY(!wantedAtFrame.isEmpty());
        QCOMPARE(wantedAtFrame[0], 1);
        QCOMPARE(slave.wanted[0].mode, quint8(ViewMode::FitAlone));
        QCOMPARE(QSize(slave.wanted[0].width, slave.wanted[0].height), QSize(1320, 1062));
        QCOMPARE(slave.wanted[0].scale, quint16(125));
        QCOMPARE(slave.wanted[0].refresh, quint16(144));

        // At once, also while no pictures are wanted, and never more than a display can be.
        view.client.setPaused(true);
        view.client.setView({ ViewMode::FitBeside, 1000000, -5, 9000, 0 });
        QTRY_COMPARE(slave.wanted.size(), 2);
        QCOMPARE(slave.wanted[1].mode, quint8(ViewMode::FitBeside));
        QCOMPARE(QSize(slave.wanted[1].width, slave.wanted[1].height), QSize(8192, 480));
        QCOMPARE(slave.wanted[1].scale, quint16(500));
        QCOMPARE(slave.wanted[1].refresh, quint16(24));
        view.client.setView({ quint8(ViewMode::Closed + 1), 1320, 1062 }); // not known
        view.client.setView({ ViewMode::FitBeside, 1400, 1000 });
        QTRY_COMPARE(slave.wanted.size(), 3);
        QCOMPARE(slave.wanted[2].width, 1400);

        // Told again after the connection was lost, which the slave does not take for closing.
        view.client.setPaused(false);
        slave.view.stop();
        QTRY_COMPARE_WITH_TIMEOUT(slave.wanted.size(), 4, 10000);
        QCOMPARE(slave.wanted[3].width, 1400);

        // Closed by the user. The slave hears of it although pictures are on their way.
        view.client.leave();
        QTRY_COMPARE(slave.wanted.size(), 5);
        QCOMPARE(slave.wanted[4].mode, quint8(ViewMode::Closed));
        QCOMPARE(slave.view.isViewing(), false);
        QTest::qWait(1500);
        QCOMPARE(slave.view.isViewing(), false);
        QCOMPARE(master.status[1].state, SlaveStatus::Connected);
    }

    void theVirtualDisplaysStatusComesWithTheScreens()
    {
        ViewSlave slave(m_key);
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });
        QTRY_COMPARE(slave.master.count(), 1);
        View view;
        view.client.connectTo("127.0.0.1", slave.session.port(), m_key);
        QTRY_COMPARE(slave.viewing.count(), 1);

        slave.view.setDisplay(DisplayStatus::Off); // nothing to send yet
        slave.view.sendState({ ScreenStatus::Showing, 0, 0, 2560, 1440 });
        slave.view.setDisplay(DisplayStatus::On);
        slave.view.setDisplay(DisplayStatus::On);
        QTRY_COMPARE(view.states.count(), 2);
        QTest::qWait(100);
        QCOMPARE(view.states.count(), 2);
        QCOMPARE(view.states[0][0].value<ScreenState>().display, quint8(DisplayStatus::Off));
        QCOMPARE(view.states[1][0].value<ScreenState>().display, quint8(DisplayStatus::On));
        QCOMPARE(view.states[1][0].value<ScreenState>().width, 2560);
    }

    void aWrongKeyShowsNothing()
    {
        ViewSlave slave(m_key);
        Master master;
        master.hub.setSlaves({ slave.config(1, m_key) });
        QTRY_COMPARE(slave.master.count(), 1);
        for (const SecretKey &key : { m_otherKey, bulkKey(m_key) }) {
            View view;
            view.client.connectTo("127.0.0.1", slave.session.port(), key);
            QTest::qWait(500);
            QCOMPARE(view.connected.count(), 0);
            QCOMPARE(slave.viewing.count(), 0);
        }
        QCOMPARE(master.status[1].state, SlaveStatus::Connected);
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

    void aFileThatStartsOnADeadConnectionFails()
    {
        QTemporaryDir source;
        QTemporaryDir slaveFolder;
        const QString path = makeFile(source.filePath("small.bin"), 1000);

        BulkSlave slave(m_key, slaveFolder.path());
        BulkMaster master;
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(slave.ready.count(), 1);

        // The slave goes away, and the master only finds out while it announces the file: the
        // message before that is what makes Windows notice.
        slave.session.stop();
        slave.listener.stop();
        slave.bulk.disconnectAll();
        master.bulk.sendClipboardText("into the void");
        QTest::qSleep(100);
        master.bulk.sendFile(1, 1, path);
        QTRY_COMPARE(master.finished.count(), 1);
        QCOMPARE(master.finished[0][1].toBool(), false);
    }

    void aSyncPassCopiesWhatIsMissing()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        const QString nested = QString::fromUtf8("alt klasör/derin/şubat.bin");
        const QString notes = makeFileIn(masterFolder.path(), "notes.txt", 1000);
        const QString big = makeFileIn(masterFolder.path(), nested, 700 * 1024);
        makeFileIn(slaveFolder.path(), "only-here.txt", 10);
        // An old file keeps its date on the other PC.
        const qint64 old = 1577934245678;
        {
            QFile file(notes);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::fromMSecsSinceEpoch(old), QFileDevice::FileModificationTime));
        }

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        master.setPair({ "p1", "Work", true, false, false, masterFolder.path() });
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.slaveFolders.value("p1"), slaveFolder.path());
        QCOMPARE(slave.defined.size(), 1);
        QCOMPARE(slave.defined[0].name, QString("Work"));
        QCOMPARE(slave.defined[0].folder, masterFolder.path());

        master.bulk.startSync("p1", 0);
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").copied, 2);
        QCOMPARE(master.log.last("p1").deleted, 0);
        QCOMPARE(master.log.last("p1").skipped, 0);
        QCOMPARE(slave.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(slave.log.last("p1").copied, 2);
        QCOMPARE(fileDigest(slaveFolder.filePath("notes.txt")), fileDigest(notes));
        QCOMPARE(fileDigest(slaveFolder.filePath(nested)), fileDigest(big));
        QCOMPARE(modifiedMs(slaveFolder.filePath("notes.txt")), old);
        QCOMPARE(modifiedMs(slaveFolder.filePath(nested)), modifiedMs(big));
        QVERIFY(QFile::exists(slaveFolder.filePath("only-here.txt"))); // what only the destination has stays
        QVERIFY(partFiles(slaveFolder.path()).isEmpty());
        // None of it shows up among the transfers of the Files page.
        QCOMPARE(master.finished.count(), 0);
        QCOMPARE(slave.incoming.count(), 0);
        QCOMPARE(slave.finished.count(), 0);

        // The folders match now, so the next pass copies nothing.
        master.bulk.startSync("p1", 0);
        QTRY_COMPARE(master.log.count("p1", SyncStatus::Done), 2);
        QCOMPARE(master.log.last("p1").copied, 0);

        // A new file is the only one sent after that.
        const QString added = makeFileIn(masterFolder.path(), "sub/added.txt", 300);
        slave.bulk.startSync("p1", 0); // the button on the destination works too
        QTRY_COMPARE(master.log.count("p1", SyncStatus::Done), 3);
        QCOMPARE(master.log.last("p1").copied, 1);
        QCOMPARE(fileDigest(slaveFolder.filePath("sub/added.txt")), fileDigest(added));
    }

    void aFirstPassThatWouldReplaceFilesWaitsForConfirmation()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        const QString report = makeFileIn(masterFolder.path(), "report.txt", 2000);
        makeFileIn(slaveFolder.path(), "report.txt", 500);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        SyncPair pair{ "p1", "Work", true, false, false, masterFolder.path() };
        master.setPair(pair);
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.slaveFolders.value("p1"), slaveFolder.path());

        master.bulk.startSync("p1", 0);
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Held);
        QCOMPARE(master.log.last("p1").replaces, 1);
        QCOMPARE(slave.log.last("p1").state, SyncStatus::Held);
        QCOMPARE(slave.log.last("p1").replaces, 1);
        QCOMPARE(QFileInfo(slaveFolder.filePath("report.txt")).size(), 500);

        // Either PC can confirm; here the slave does.
        slave.bulk.startSync("p1", SyncFlag::Confirmed);
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").copied, 1);
        QCOMPARE(fileDigest(slaveFolder.filePath("report.txt")), fileDigest(report));
        QVERIFY(partFiles(slaveFolder.path()).isEmpty());

        // Once a pass has completed, the master marks the pair and changed files are replaced
        // without asking.
        pair.synced = true;
        master.setPair(pair);
        makeFile(report, 3000);
        master.bulk.startSync("p1", 0);
        QTRY_COMPARE(master.log.count("p1", SyncStatus::Done), 2);
        QCOMPARE(master.log.last("p1").copied, 1);
        QCOMPARE(fileDigest(slaveFolder.filePath("report.txt")), fileDigest(report));
    }

    void aPairCanSyncFromTheSlaveAndDelete()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        const QString keep = makeFileIn(slaveFolder.path(), "keep.txt", 1234);
        const QString inner = makeFileIn(slaveFolder.path(), "sub/inner.txt", 99);
        makeFileIn(masterFolder.path(), "stray.txt", 10);
        makeFileIn(masterFolder.path(), "old/dir/gone.txt", 10);
        makeFileIn(masterFolder.path(), "sub/other.txt", 10);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        SyncPair pair{ "p1", "Work", false, false, false, masterFolder.path() };
        master.setPair(pair);
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.slaveFolders.value("p1"), slaveFolder.path());

        // The master is the destination here: its Sync button asks the slave to start.
        master.bulk.startSync("p1", 0);
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").copied, 2);
        QCOMPARE(master.log.last("p1").deleted, 0);
        QTRY_COMPARE(slave.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(fileDigest(masterFolder.filePath("keep.txt")), fileDigest(keep));
        QCOMPARE(fileDigest(masterFolder.filePath("sub/inner.txt")), fileDigest(inner));
        QVERIFY(QFile::exists(masterFolder.filePath("stray.txt")));
        QVERIFY(QFile::exists(masterFolder.filePath("old/dir/gone.txt")));

        // A request cannot make a pair delete that is not set to.
        slave.bulk.startSync("p1", SyncFlag::Delete | SyncFlag::Confirmed);
        QTRY_COMPARE(slave.log.count("p1", SyncStatus::Done), 2);
        QCOMPARE(slave.log.last("p1").deleted, 0);

        // Set to delete: what the source does not have goes to the Recycle Bin, along with the
        // directories that this empties.
        pair.deleteExtras = true;
        master.setPair(pair);
        slave.bulk.startSync("p1", SyncFlag::Confirmed);
        QTRY_COMPARE(slave.log.count("p1", SyncStatus::Done), 3);
        QCOMPARE(slave.log.last("p1").copied, 0);
        QCOMPARE(slave.log.last("p1").deleted, 3);
        QCOMPARE(slave.log.last("p1").skipped, 0);
        QVERIFY(!QFile::exists(masterFolder.filePath("stray.txt")));
        QVERIFY(!QFile::exists(masterFolder.filePath("old")));
        QVERIFY(!QFile::exists(masterFolder.filePath("sub/other.txt")));
        QVERIFY(QFile::exists(masterFolder.filePath("keep.txt")));
        QVERIFY(QFile::exists(masterFolder.filePath("sub/inner.txt")));
    }

    void anAutomaticPairSyncsAsSoonAsItCan()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        const QString notes = makeFileIn(masterFolder.path(), "notes.txt", 1000);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        master.setPair({ "p1", "Work", true, true, false, masterFolder.path() });
        QVERIFY(master.attach({ slave.config(1, m_key) }));

        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").copied, 1);
        QCOMPARE(fileDigest(slaveFolder.filePath("notes.txt")), fileDigest(notes));
        QCOMPARE(master.log.count("p1", SyncStatus::Done), 1); // once, not on every exchange of the pairs
    }

    void anAutomaticPairDeletesWhatTheSourceDropped_data()
    {
        QTest::addColumn<bool>("toSlave");
        QTest::newRow("to the slave") << true;
        QTest::newRow("from the slave") << false;
    }

    void anAutomaticPairDeletesWhatTheSourceDropped()
    {
        QFETCH(bool, toSlave);
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        const QTemporaryDir &source = toSlave ? masterFolder : slaveFolder;
        const QTemporaryDir &destination = toSlave ? slaveFolder : masterFolder;
        makeFileIn(source.path(), "keep.txt", 100);
        makeFileIn(source.path(), "sub/drop.txt", 100);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        SyncPair pair{ "p1", "Work", toSlave, true, false, masterFolder.path(), true };
        master.setPair(pair);
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.log.count("p1", SyncStatus::Done), 1);
        QVERIFY(QFile::exists(destination.filePath("sub/drop.txt")));
        QCOMPARE(master.log.last("p1").pair, pair);

        // The app notes that a pass has completed, and the watcher reports the deleted file.
        pair.synced = true;
        master.setPair(pair);
        QVERIFY(QFile::remove(source.filePath("sub/drop.txt")));
        (toSlave ? master.bulk : slave.bulk).startSync("p1", 0);
        QTRY_COMPARE(master.log.count("p1", SyncStatus::Done), 2);
        QCOMPARE(master.log.last("p1").deleted, 1);
        QTRY_COMPARE(slave.log.last("p1").deleted, 1);
        QVERIFY(!QFile::exists(destination.filePath("sub")));
        QVERIFY(QFile::exists(destination.filePath("keep.txt")));
        QCOMPARE(master.log.count("p1", SyncStatus::Held), 0);
    }

    void turningDeletingOnAsksOnce()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        makeFileIn(masterFolder.path(), "report.txt", 2000);
        makeFileIn(slaveFolder.path(), "report.txt", 500);
        makeFileIn(slaveFolder.path(), "extra.txt", 10);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        SyncPair pair{ "p1", "Work", true, true, false, masterFolder.path(), true };
        master.setPair(pair);
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Held);
        QCOMPARE(master.log.last("p1").replaces, 1);
        QCOMPARE(master.log.last("p1").deletes, 1);
        QTRY_COMPARE(slave.log.last("p1").state, SyncStatus::Held);
        QCOMPARE(slave.log.last("p1").deletes, 1);
        QCOMPARE(QFileInfo(slaveFolder.filePath("report.txt")).size(), 500);
        QVERIFY(QFile::exists(slaveFolder.filePath("extra.txt")));

        master.bulk.startSync("p1", SyncFlag::Confirmed);
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").copied, 1);
        QCOMPARE(master.log.last("p1").deleted, 1);
        QVERIFY(!QFile::exists(slaveFolder.filePath("extra.txt")));

        // Settled from here on.
        pair.synced = true;
        master.setPair(pair);
        makeFileIn(slaveFolder.path(), "another.txt", 10);
        master.bulk.startSync("p1", 0);
        QTRY_COMPARE(master.log.count("p1", SyncStatus::Done), 2);
        QCOMPARE(master.log.last("p1").deleted, 1);
        QCOMPARE(master.log.count("p1", SyncStatus::Held), 1);
    }

    void anEmptySourceAlwaysAsks_data()
    {
        QTest::addColumn<bool>("toSlave");
        QTest::newRow("to the slave") << true;
        QTest::newRow("from the slave") << false;
    }

    void anEmptySourceAlwaysAsks()
    {
        QFETCH(bool, toSlave);
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        const QTemporaryDir &destination = toSlave ? slaveFolder : masterFolder;
        makeFileIn(destination.path(), "a.txt", 10);
        makeFileIn(destination.path(), "b.txt", 10);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        master.slaveFolders["p1"] = slaveFolder.path();
        master.setPair({ "p1", "Work", toSlave, true, true, masterFolder.path(), true }); // settled
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Held);
        QCOMPARE(master.log.last("p1").deletes, 2);
        QVERIFY(QFile::exists(destination.filePath("a.txt")));

        master.bulk.startSync("p1", SyncFlag::Confirmed);
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").deleted, 2);
    }

    void aSlaveFolderTheAppDoesNotKnowYetAsks_data()
    {
        QTest::addColumn<bool>("toSlave");
        QTest::newRow("to the slave") << true;
        QTest::newRow("from the slave") << false;
    }

    // The slave chose another folder while the master still has the old one down as settled.
    void aSlaveFolderTheAppDoesNotKnowYetAsks()
    {
        QFETCH(bool, toSlave);
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        makeFileIn(masterFolder.path(), "of-the-master.txt", 10);
        makeFileIn(slaveFolder.path(), "of-the-slave.txt", 10);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        master.slaveFolders["p1"] = "C:/the/folder/before";
        master.setPair({ "p1", "Work", toSlave, true, true, masterFolder.path(), true });
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Held);
        QCOMPARE(master.log.last("p1").deletes, 1);
        QVERIFY(QFile::exists(masterFolder.filePath("of-the-master.txt")));
        QVERIFY(QFile::exists(slaveFolder.filePath("of-the-slave.txt")));
    }

    // The list crossed the slave's change of folder on the way.
    void aListMeantForAnotherFolderAsks()
    {
        QTemporaryDir folder;
        makeFileIn(folder.path(), "precious.txt", 10);
        FolderSync slave;
        QList<SyncNeed> answers;
        QObject::connect(&slave, &FolderSync::send, &slave, [&](const Message &message) {
            if (const SyncNeed *need = std::get_if<SyncNeed>(&message))
                answers.append(*need);
        });
        slave.setPairs({ { SyncPair{ "p1", "Work", true, true, true, folder.path(), true }, BulkHub::kMasterPeer } });
        slave.setConnected(true);

        const quint8 flags = SyncFlag::Delete | SyncFlag::Confirmed;
        slave.onMessage(SyncList{ "p1", flags, { { "new.txt", 1, 1 } }, {}, "C:/the/folder/before" });
        QCOMPARE(answers.size(), 1);
        QCOMPARE(answers[0].held, true);
        QCOMPARE(answers[0].deletes, 1u);

        slave.onMessage(SyncList{ "p1", flags, { { "new.txt", 1, 1 } }, {}, folder.path() });
        QCOMPARE(answers.size(), 2);
        QCOMPARE(answers[1].held, false);
        QVERIFY(QFile::exists(folder.filePath("precious.txt"))); // deleted at the end of a pass only
    }

    void anotherFolderDuringAPassIsLeftAlone()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir oldFolder;
        QTemporaryDir newFolder;
        QTemporaryDir received;
        for (int i = 0; i < 200; ++i)
            makeFileIn(masterFolder.path(), QString("f%1.bin").arg(i), 50000);
        makeFileIn(oldFolder.path(), "notes.txt", 10);
        makeFileIn(newFolder.path(), "notes.txt", 20); // the same names as in the other two
        makeFileIn(newFolder.path(), "f199.bin", 30);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = oldFolder.path();
        SyncMaster master;
        master.slaveFolders["p1"] = oldFolder.path();
        master.setPair({ "p1", "Work", true, true, true, masterFolder.path(), true }); // settled for the old folder
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_VERIFY(slave.log.last("p1").state == SyncStatus::Copying && slave.log.last("p1").done > 3);

        slave.folders["p1"] = newFolder.path();
        slave.apply();
        QVERIFY(master.log.comesToRest("p1"));
        QVERIFY(slave.log.comesToRest("p1"));

        // The running pass stopped, and the one with the new folder waits for confirmation.
        QCOMPARE(slave.log.count("p1", SyncStatus::Failed), 1);
        QCOMPARE(master.log.count("p1", SyncStatus::Done), 0);
        QCOMPARE(master.log.last("p1").state, SyncStatus::Held);
        QCOMPARE(master.log.last("p1").replaces, 1);
        QCOMPARE(master.log.last("p1").deletes, 1);
        QCOMPARE(QDir(newFolder.path()).entryList(QDir::Files), QStringList({ "f199.bin", "notes.txt" }));
        QCOMPARE(QFileInfo(newFolder.filePath("notes.txt")).size(), 20);
        QCOMPARE(QFileInfo(newFolder.filePath("f199.bin")).size(), 30);
        QVERIFY(QFile::exists(oldFolder.filePath("notes.txt")));
        QVERIFY(partFiles(oldFolder.path()).isEmpty());
    }

    void filesOfAStoppedPassStayOutOfTheNextOne()
    {
        QTemporaryDir oldFolder;
        QTemporaryDir newFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        for (int i = 0; i < 200; ++i) {
            makeFileIn(oldFolder.path(), QString("f%1.bin").arg(i), 50000);
            makeFileIn(newFolder.path(), QString("f%1.bin").arg(i), 20000);
        }

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        SyncPair pair{ "p1", "Work", true, false, false, oldFolder.path() };
        master.setPair(pair);
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.slaveFolders.value("p1"), slaveFolder.path());
        master.bulk.startSync("p1", 0);
        QTRY_VERIFY(master.log.last("p1").state == SyncStatus::Copying && master.log.last("p1").done > 3);

        // Most of the old folder's files are still waiting to be sent when the next pass starts.
        pair.folder = newFolder.path();
        master.setPair(pair);
        master.bulk.startSync("p1", SyncFlag::Confirmed);
        QVERIFY(master.log.comesToRest("p1"));
        QCOMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").skipped, 0);
        for (int i = 0; i < 200; ++i)
            QCOMPARE(QFileInfo(slaveFolder.filePath(QString("f%1.bin").arg(i))).size(), 20000);
    }

    // The slave takes a moment to hear of a new direction, and until then would refuse the list.
    void aNewDirectionWaitsForTheOtherPc()
    {
        QTemporaryDir folder;
        FolderSync master;
        master.setMaster(true);
        int lists = 0;
        QObject::connect(&master, &FolderSync::send, &master, [&](const Message &message) {
            lists += std::holds_alternative<SyncList>(message);
        });
        SyncPair pair{ "p1", "Work", false, true, false, folder.path() };
        SyncPair ofTheSlave = pair;
        ofTheSlave.folder = "C:/the/folder/of/the/slave";
        master.setPairs({ { pair, 1 } });
        master.setConnected(true);
        master.onMessage(SyncPairs{ { ofTheSlave } });

        pair.toSlave = true;
        master.setPairs({ { pair, 1 } });
        QCOMPARE(lists, 0);
        ofTheSlave.toSlave = true;
        master.onMessage(SyncPairs{ { ofTheSlave } });
        QCOMPARE(lists, 1);
    }

    void anotherDirectionDuringAPassStopsIt()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        for (int i = 0; i < 200; ++i)
            makeFileIn(masterFolder.path(), QString("f%1.bin").arg(i), 50000);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        SyncPair pair{ "p1", "Work", true, true, false, masterFolder.path() };
        master.setPair(pair);
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_VERIFY(master.log.last("p1").state == SyncStatus::Copying && master.log.last("p1").done > 3);

        // The slave is the source now. What it has came from the master, so nothing is copied back.
        pair.toSlave = false;
        master.setPair(pair);
        QVERIFY(master.log.comesToRest("p1"));
        QVERIFY(slave.log.comesToRest("p1"));
        QCOMPARE(master.log.count("p1", SyncStatus::Failed), 1);
        QCOMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(slave.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").copied, 0);

        // And the Sync button works.
        makeFileIn(slaveFolder.path(), "new.txt", 10);
        master.bulk.startSync("p1", 0);
        QTRY_VERIFY(QFile::exists(masterFolder.filePath("new.txt")));
    }

    void whatTheSourceCannotReadIsNotDeleted()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        makeFileIn(masterFolder.path(), "keep.txt", 10);
        makeFileIn(masterFolder.path(), "private/diary.txt", 10);
        makeFileIn(slaveFolder.path(), "private/diary.txt", 10);
        makeFileIn(slaveFolder.path(), "extra.txt", 10);
        const Unreadable denied(masterFolder.filePath("private"));
        QVERIFY(denied.ok);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        master.slaveFolders["p1"] = slaveFolder.path();
        master.setPair({ "p1", "Work", true, true, true, masterFolder.path(), true });
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(master.log.last("p1").copied, 1);
        QCOMPARE(master.log.last("p1").deleted, 1);
        QCOMPARE(master.log.last("p1").skipped, 1); // the folder
        QVERIFY(QFile::exists(slaveFolder.filePath("private/diary.txt")));
        QVERIFY(!QFile::exists(slaveFolder.filePath("extra.txt")));
    }

    void aPairDoesNotSyncUntilBothFoldersAreChosen()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        const QString notes = makeFileIn(masterFolder.path(), "notes.txt", 1000);

        SyncSlave slave(m_key, received.path());
        SyncMaster master;
        master.setPair({ "p1", "Work", true, true, false, masterFolder.path() });
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_VERIFY(master.slaveFolders.contains("p1"));
        QVERIFY(master.slaveFolders.value("p1").isEmpty());

        master.bulk.startSync("p1", 0);
        slave.bulk.startSync("p1", 0);
        QTest::qWait(200);
        QVERIFY(master.log.statuses.isEmpty());
        QVERIFY(slave.log.statuses.isEmpty());

        // The slave's user picks the folder; the pair is automatic, so that starts it.
        slave.folders["p1"] = slaveFolder.path();
        slave.apply();
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Done);
        QCOMPARE(fileDigest(slaveFolder.filePath("notes.txt")), fileDigest(notes));
    }

    void aFolderThatIsGoneFailsThePass()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        makeFileIn(slaveFolder.path(), "precious.txt", 10);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        master.setPair({ "p1", "Work", true, false, false, masterFolder.filePath("unplugged"), true });
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.slaveFolders.value("p1"), slaveFolder.path());

        // Not an empty source: that would empty the destination.
        master.bulk.startSync("p1", SyncFlag::Confirmed);
        QTRY_COMPARE(master.log.last("p1").state, SyncStatus::Failed);
        QTRY_COMPARE(slave.log.last("p1").state, SyncStatus::Failed);
        QVERIFY(!slave.log.last("p1").error.isEmpty());
        QVERIFY(QFile::exists(slaveFolder.filePath("precious.txt")));
    }

    void losingTheConnectionFailsTheSyncPass()
    {
        QTemporaryDir masterFolder;
        QTemporaryDir slaveFolder;
        QTemporaryDir received;
        makeFileIn(masterFolder.path(), "big.bin", 48 * 1024 * 1024);

        SyncSlave slave(m_key, received.path());
        slave.folders["p1"] = slaveFolder.path();
        SyncMaster master;
        master.setPair({ "p1", "Work", true, false, false, masterFolder.path() });
        QVERIFY(master.attach({ slave.config(1, m_key) }));
        QTRY_COMPARE(master.slaveFolders.value("p1"), slaveFolder.path());

        // The master drops the connection as soon as the file has started to arrive.
        QTimer watch;
        QObject::connect(&watch, &QTimer::timeout, &watch, [&] {
            if (!partFiles(slaveFolder.path()).isEmpty()) {
                watch.stop();
                master.bulk.disconnectPeer(1);
            }
        });
        watch.start(0);
        master.bulk.startSync("p1", 0);

        QTRY_COMPARE(slave.log.last("p1").state, SyncStatus::Failed);
        QCOMPARE(master.log.last("p1").state, SyncStatus::Failed);
        QVERIFY(partFiles(slaveFolder.path()).isEmpty());
        QVERIFY(!QFile::exists(slaveFolder.filePath("big.bin")));
    }
};

QTEST_GUILESS_MAIN(TestSession)
#include "tst_session.moc"
