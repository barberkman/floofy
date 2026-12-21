#include "AppController.h"

#include "net/MasterHub.h"
#include "net/SlaveSession.h"
#include "platform/win/InputCapture.h"
#include "platform/win/InputInjector.h"
#include "platform/win/Screens.h"
#include "transfer/BulkHub.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSEngine>
#include <QLocale>
#include <QNetworkInterface>
#include <QScreen>
#include <QStandardPaths>
#include <QUrl>

using namespace floofy;

namespace {

AppController *s_instance = nullptr;

QString testMessage(const TestResult &result, const QString &address, int port)
{
    switch (result.error) {
    case ConnectError::None:
        if (result.udpOk)
            return AppController::tr("Connected. Round trip %1 ms.").arg(result.rttMs, 0, 'f', 1);
        return AppController::tr("Connected, but the mouse channel is blocked. Allow UDP port %1 in the slave's firewall.").arg(port);
    case ConnectError::NoAnswer:
        return AppController::tr("No answer from %1:%2. Check the address, that Floofy runs as Slave there, and its firewall.").arg(address).arg(port);
    case ConnectError::Refused:
        return AppController::tr("%1 answered, but nothing listens on port %2. Is Floofy running as Slave there?").arg(address).arg(port);
    case ConnectError::KeyMismatch:
        return AppController::tr("The key does not match the one set on the slave.");
    case ConnectError::VersionMismatch:
        return AppController::tr("The slave runs a different version of Floofy.");
    case ConnectError::Lost:
        return AppController::tr("The connection dropped during the test.");
    }
    return QString();
}

} // namespace

AppController::AppController(const QString &dataDir, const QString &profile, QObject *parent)
    : QObject(parent)
    , m_settings(dataDir + "/settings.ini", QSettings::IniFormat)
{
    s_instance = this;

    m_role = Role(m_settings.value("role", Unset).toInt());
    const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString folder = profile.isEmpty() ? "Floofy" : "Floofy-" + profile;
    m_receiveFolder = m_settings.value("receiveFolder", downloads + "/" + folder).toString();
    m_sharing = m_settings.value("sharing", true).toBool();
    m_listenPort = m_settings.value("listenPort", kDefaultPort).toInt();
    m_slaveKey = m_settings.value("slaveKey").toString();
    m_slaves.load(m_settings);

    // Monitors can be plugged in, removed or rearranged while the app runs.
    m_monitors = Screens::monitors();
    normalizeLayout();
    const auto watch = [this](QScreen *screen) {
        connect(screen, &QScreen::geometryChanged, this, &AppController::refreshScreens);
    };
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (QScreen *screen : screens)
        watch(screen);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this, watch](QScreen *screen) {
        watch(screen);
        refreshScreens();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &AppController::refreshScreens);

    connect(&m_slaves, &SlaveListModel::connectedCountChanged, this, &AppController::updateSummary);

    // The slave page shows this PC's addresses; they change when a cable is plugged in.
    m_addressTimer.setInterval(5000);
    connect(&m_addressTimer, &QTimer::timeout, this, &AppController::refreshLocalAddresses);

    // Clipboard and files run on their own thread: disk and image work must never sit in front
    // of input on the network thread.
    m_bulk = new BulkHub;
    m_bulk->moveToThread(&m_bulkThread);
    connect(&m_bulkThread, &QThread::finished, m_bulk, &QObject::deleteLater);
    connect(&m_clipboard, &ClipboardSync::textCopied, m_bulk, &BulkHub::sendClipboardText);
    connect(&m_clipboard, &ClipboardSync::imageCopied, m_bulk, &BulkHub::sendClipboardImage);
    connect(m_bulk, &BulkHub::clipboardReceived, &m_clipboard, &ClipboardSync::apply);
    connect(m_bulk, &BulkHub::peerReadyChanged, this, [this](int peerId, bool ready) {
        if (ready)
            m_fileTargets.insert(peerId);
        else
            m_fileTargets.remove(peerId);
        emit fileTargetsChanged();
    });
    connect(m_bulk, &BulkHub::incomingStarted, this, [this](int id, int peerId, const QString &name, qint64 size) {
        m_transfers.add(id, name, true, peerName(peerId), size);
    });
    connect(m_bulk, &BulkHub::transferProgress, &m_transfers, &TransferModel::setProgress);
    connect(m_bulk, &BulkHub::transferFinished, this, [this](int id, bool ok, const QString &message) {
        m_transfers.finish(id, ok, message);
        if (ok && m_transfers.isIncoming(id))
            emit notify(tr("Received %1").arg(m_transfers.name(id)), "success");
        else if (!ok)
            emit notify(tr("%1: %2").arg(m_transfers.name(id), message), "danger");
    });
    QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, folder = m_receiveFolder] { bulk->setReceiveFolder(folder); });

    m_netThread.setObjectName("floofy-net");
    m_bulkThread.setObjectName("floofy-bulk");
    m_bulkThread.start();
    m_netThread.start(QThread::HighestPriority);
    applyRole();
}

AppController::~AppController()
{
    stopRole();
    m_netThread.quit();
    m_netThread.wait();
    m_bulkThread.quit();
    m_bulkThread.wait();
    s_instance = nullptr;
}

AppController *AppController::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

void AppController::setRole(Role role)
{
    if (role == m_role)
        return;
    m_role = role;
    m_settings.setValue("role", int(role));
    applyRole();
    emit roleChanged();
}

// Stops whatever the current role runs. The order matters: the hub calls into the capture from
// the network thread, and the capture's hook thread wakes the hub.
void AppController::stopRole()
{
    QMetaObject::invokeMethod(m_bulk, &BulkHub::disconnectAll);
    if (m_hub) {
        m_hub->disconnect(this);
        m_hub->disconnect(m_capture);
        // Let a call into the capture that is already running on the network thread finish.
        QMetaObject::invokeMethod(m_hub, [] {}, Qt::BlockingQueuedConnection);
        delete m_capture;
        m_capture = nullptr;
        m_hub->deleteLater();
        m_hub = nullptr;
    }
    if (m_slave) {
        m_slave->disconnect(this);
        // Whatever the master still holds down on this PC is released first.
        QMetaObject::invokeMethod(m_injector, &InputInjector::leave);
        m_slave->deleteLater();
        m_injector->deleteLater();
        m_slave = nullptr;
        m_injector = nullptr;
    }
}

// Tears down what the previous role ran and starts the new role's side.
void AppController::applyRole()
{
    stopRole();
    const QList<SlaveEntry> entries = m_slaves.entries();
    for (const SlaveEntry &entry : entries)
        m_slaves.setStatus(entry.id, SlaveStatus());
    m_listening = false;
    m_masterAddress.clear();
    m_addressTimer.stop();
    if (m_activeSlave != 0) {
        m_activeSlave = 0;
        emit activeSlaveChanged();
    }

    if (m_role == Master) {
        m_hub = new MasterHub(&m_queue);
        m_hub->moveToThread(&m_netThread);
        connect(m_hub, &MasterHub::statusChanged, this, [this](int id, const SlaveStatus &status) {
            // Remember the slave's screen size: the layout needs it while the slave is offline.
            const SlaveEntry *entry = m_slaves.find(id);
            if (entry && status.screen.isValid() && status.screen != entry->screen) {
                SlaveEntry changed = *entry;
                changed.screen = status.screen;
                m_slaves.update(changed);
                m_slaves.save(m_settings);
                normalizeLayout();
                applyLayout();
            }
            m_slaves.setStatus(id, status);
        });
        connect(m_hub, &MasterHub::testFinished, this, [this](int requestId, const TestResult &result) {
            if (requestId != m_testRequest)
                return;
            m_testing = false;
            emit testingChanged();
            emit testFinished(result.error == ConnectError::None && result.udpOk,
                              testMessage(result, m_testAddress, m_testPort));
        });

        m_capture = new InputCapture(&m_queue, [hub = m_hub] {
            QMetaObject::invokeMethod(hub, &MasterHub::flush, Qt::QueuedConnection);
        });
        // Straight from the network thread: taking control back from a lost slave must not
        // wait for the GUI.
        connect(m_hub, &MasterHub::connectedChanged, m_capture,
                [capture = m_capture](int id, bool connected) { capture->setConnected(id, connected); },
                Qt::DirectConnection);
        // Clipboard and files get their own connection to each slave once it is reachable.
        connect(m_hub, &MasterHub::connectedChanged, this, [this](int id, bool connected) {
            const SlaveEntry *entry = m_slaves.find(id);
            if (connected && entry) {
                QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, id, address = entry->address, port = entry->port,
                                                   key = keyFor(entry->key)] { bulk->connectPeer(id, address, port, key); });
            } else {
                QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, id] { bulk->disconnectPeer(id); });
            }
        });
        connect(m_capture, &InputCapture::activeChanged, this, [this](int slaveId) {
            m_activeSlave = slaveId;
            emit activeSlaveChanged();
            updateSummary();
        });
        applyLayout();
        applyMaster();
    } else if (m_role == Slave) {
        m_slave = new SlaveSession;
        m_slave->setBulkThread(&m_bulkThread);
        m_slave->moveToThread(&m_netThread);
        connect(m_slave, &SlaveSession::bulkLinkReady, m_bulk, &BulkHub::adoptLink);
        m_injector = new InputInjector;
        m_injector->moveToThread(&m_netThread);
        // Both live on the network thread, so input goes from socket to SendInput directly.
        connect(m_slave, &SlaveSession::enter, m_injector, &InputInjector::enter);
        connect(m_slave, &SlaveSession::move, m_injector, &InputInjector::move);
        connect(m_slave, &SlaveSession::button, m_injector, &InputInjector::button);
        connect(m_slave, &SlaveSession::wheel, m_injector, &InputInjector::wheel);
        connect(m_slave, &SlaveSession::key, m_injector, &InputInjector::key);
        connect(m_slave, &SlaveSession::leave, m_injector, &InputInjector::leave);
        connect(m_slave, &SlaveSession::listeningChanged, this, [this](bool listening, const QString &error) {
            m_listening = listening;
            m_listenError = error;
            updateSlaveStatus();
        });
        connect(m_slave, &SlaveSession::masterChanged, this, [this](bool connected, const QString &address) {
            m_masterAddress = connected ? address : QString();
            if (!connected)
                QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk] { bulk->disconnectPeer(BulkHub::kMasterPeer); });
            updateSlaveStatus();
        });
        refreshLocalAddresses();
        m_addressTimer.start();
        applySlave();
    }
    updateSlaveStatus();
    updateSummary();
}

// Tells the hub which slaves to hold a connection to: all of them, or none while sharing is off.
void AppController::applyMaster()
{
    if (!m_hub)
        return;
    QList<SlaveConfig> configs;
    if (m_sharing) {
        for (const SlaveEntry &entry : m_slaves.entries())
            configs.append(SlaveConfig{ entry.id, entry.address, entry.port, keyFor(entry.key) });
    }
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, configs] { hub->setSlaves(configs); });
}

void AppController::applySlave()
{
    if (!m_slave)
        return;
    if (m_slaveKey.isEmpty()) {
        // Without a key anyone on the network could take control, so do not listen at all.
        QMetaObject::invokeMethod(m_slave, [slave = m_slave] { slave->stop(); });
        m_listening = false;
        m_listenError.clear();
        updateSlaveStatus();
        return;
    }
    const SecretKey key = keyFor(m_slaveKey);
    const quint16 port = quint16(m_listenPort);
    const QSize screen = Screens::desktop().size();
    QMetaObject::invokeMethod(m_slave, [slave = m_slave, port, key, screen] { slave->listen(port, key, screen); });
}

void AppController::setSharing(bool sharing)
{
    if (sharing == m_sharing)
        return;
    m_sharing = sharing;
    m_settings.setValue("sharing", sharing);
    applyMaster();
    emit sharingChanged();
}

int AppController::saveSlave(int id, const QString &name, const QString &address, int port, const QString &key)
{
    SlaveEntry entry;
    if (const SlaveEntry *existing = m_slaves.find(id))
        entry = *existing;
    entry.name = name.trimmed();
    entry.address = address.trimmed();
    entry.port = quint16(port);
    entry.key = key;
    if (entry.id == 0) {
        // A new slave starts to the right of everything; drag it in the layout view to move it.
        const QRect bounds = layoutBounds();
        entry.position = QPoint(bounds.x() + bounds.width(), m_monitors.value(0).y());
        entry.id = m_slaves.add(entry);
        normalizeLayout();
    } else {
        m_slaves.update(entry);
    }
    m_slaves.save(m_settings);
    applyLayout();
    applyMaster();
    return entry.id;
}

void AppController::removeSlave(int id)
{
    m_slaves.remove(id);
    m_slaves.save(m_settings);
    normalizeLayout();
    applyLayout();
    applyMaster();
}

QVariantList AppController::monitors() const
{
    QVariantList list;
    for (const QRect &monitor : m_monitors) {
        list.append(QVariantMap{ { "x", monitor.x() }, { "y", monitor.y() },
                                 { "width", monitor.width() }, { "height", monitor.height() } });
    }
    return list;
}

QRect AppController::layoutBounds() const
{
    QRect bounds;
    for (const QRect &monitor : m_monitors)
        bounds |= monitor;
    for (const SlaveEntry &entry : m_slaves.entries())
        bounds |= QRect(entry.position, entry.screen);
    return bounds;
}

void AppController::moveSlave(int id, int x, int y)
{
    const SlaveEntry *existing = m_slaves.find(id);
    if (!existing)
        return;
    QList<QRect> others = m_monitors;
    for (const SlaveEntry &entry : m_slaves.entries()) {
        if (entry.id != id)
            others.append(QRect(entry.position, entry.screen));
    }
    SlaveEntry entry = *existing;
    entry.position = snapToEdge(entry.screen, QPoint(x, y), others);
    m_slaves.update(entry);
    m_slaves.save(m_settings);
    applyLayout();
}

void AppController::refreshScreens()
{
    m_monitors = Screens::monitors();
    if (m_slave) {
        const QSize screen = Screens::desktop().size();
        QMetaObject::invokeMethod(m_slave, [slave = m_slave, screen] { slave->setScreen(screen); });
    }
    normalizeLayout();
    applyLayout();
}

// Puts every slave's screen flush against its nearest neighbour again, after this PC's
// monitors or a slave's screen size changed. Screens that already sit right stay where they are.
void AppController::normalizeLayout()
{
    QList<QRect> placed = m_monitors;
    bool changed = false;
    const QList<SlaveEntry> entries = m_slaves.entries();
    for (SlaveEntry entry : entries) {
        const QPoint position = snapToEdge(entry.screen, entry.position, placed);
        if (position != entry.position) {
            entry.position = position;
            m_slaves.update(entry);
            changed = true;
        }
        placed.append(QRect(entry.position, entry.screen));
    }
    if (changed)
        m_slaves.save(m_settings);
}

void AppController::applyLayout()
{
    if (m_capture) {
        Layout layout;
        layout.monitors = m_monitors;
        for (const SlaveEntry &entry : m_slaves.entries())
            layout.slaves.append(SlaveScreen{ entry.id, QRect(entry.position, entry.screen) });
        m_capture->setLayout(layout);
    }
    emit layoutChanged();
}

QVariantMap AppController::slaveDetails(int id) const
{
    const SlaveEntry *entry = m_slaves.find(id);
    if (!entry)
        return {};
    return { { "name", entry->name }, { "address", entry->address }, { "port", entry->port }, { "key", entry->key } };
}

void AppController::test(const QString &address, int port, const QString &key)
{
    if (!m_hub || m_testing)
        return;
    m_testing = true;
    m_testAddress = address.trimmed();
    m_testPort = port;
    emit testingChanged();
    const int requestId = ++m_testRequest;
    const SlaveConfig config{ 0, m_testAddress, quint16(port), keyFor(key) };
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, requestId, config] { hub->test(requestId, config); });
}

void AppController::testSlave(int id)
{
    if (const SlaveEntry *entry = m_slaves.find(id))
        test(entry->address, entry->port, entry->key);
}

void AppController::setListenPort(int port)
{
    if (port == m_listenPort || port < 1 || port > 65535)
        return;
    m_listenPort = port;
    m_settings.setValue("listenPort", port);
    applySlave();
    emit slaveSettingsChanged();
}

void AppController::setSlaveKey(const QString &key)
{
    if (key == m_slaveKey)
        return;
    m_slaveKey = key;
    m_settings.setValue("slaveKey", key);
    applySlave();
    emit slaveSettingsChanged();
}

void AppController::updateSlaveStatus()
{
    QString text;
    QString tone = "neutral";
    if (m_role != Slave) {
        // nothing to show
    } else if (m_slaveKey.isEmpty()) {
        text = tr("Set a key to start listening");
        tone = "warning";
    } else if (!m_listening) {
        text = m_listenError.isEmpty() ? tr("Starting") : tr("Cannot listen on port %1: %2").arg(m_listenPort).arg(m_listenError);
        tone = m_listenError.isEmpty() ? "neutral" : "danger";
    } else if (m_masterAddress.isEmpty()) {
        text = tr("Listening on port %1").arg(m_listenPort);
    } else {
        text = tr("Master connected from %1").arg(m_masterAddress);
        tone = "success";
    }
    if (text == m_slaveStatus && tone == m_slaveStatusTone)
        return;
    m_slaveStatus = text;
    m_slaveStatusTone = tone;
    emit slaveStatusChanged();
    updateSummary();
}

void AppController::updateSummary()
{
    const SlaveEntry *active = m_slaves.find(m_activeSlave);
    if (m_role == Master && active) {
        emit summaryChanged(2, tr("Controlling %1").arg(active->name));
    } else if (m_role == Master) {
        const int connected = m_slaves.connectedCount();
        emit summaryChanged(connected > 0 ? 1 : 0, connected > 0 ? tr("%n slave(s) connected", nullptr, connected) : tr("No slave connected"));
    } else if (m_role == Slave) {
        emit summaryChanged(m_masterAddress.isEmpty() ? 0 : 1, m_slaveStatus);
    } else {
        emit summaryChanged(0, QString());
    }
}

void AppController::refreshLocalAddresses()
{
    QStringList addresses;
    const QList<QHostAddress> all = QNetworkInterface::allAddresses();
    for (const QHostAddress &address : all) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback())
            addresses.append(address.toString());
    }
    if (addresses == m_localAddresses)
        return;
    m_localAddresses = addresses;
    emit localAddressesChanged();
}

// Deriving a key takes about 0.1 s, so each passphrase is derived once.
SecretKey AppController::keyFor(const QString &passphrase)
{
    auto it = m_keys.find(passphrase);
    if (it == m_keys.end())
        it = m_keys.insert(passphrase, deriveKey(passphrase));
    return *it;
}

void AppController::chooseReceiveFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(nullptr, tr("Folder for received files"), m_receiveFolder);
    if (folder.isEmpty() || folder == m_receiveFolder)
        return;
    m_receiveFolder = folder;
    m_settings.setValue("receiveFolder", folder);
    QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, folder] { bulk->setReceiveFolder(folder); });
    emit receiveFolderChanged();
}

QString AppController::peerName(int peerId) const
{
    if (m_role == Slave)
        return tr("the master");
    const SlaveEntry *entry = m_slaves.find(peerId);
    return entry ? entry->name : tr("a slave");
}

QVariantList AppController::fileTargets() const
{
    QVariantList targets;
    if (m_role == Slave) {
        if (m_fileTargets.contains(BulkHub::kMasterPeer))
            targets.append(QVariantMap{ { "id", BulkHub::kMasterPeer }, { "name", tr("the master") } });
        return targets;
    }
    for (const SlaveEntry &entry : m_slaves.entries()) {
        if (m_fileTargets.contains(entry.id))
            targets.append(QVariantMap{ { "id", entry.id }, { "name", entry.name } });
    }
    return targets;
}

QVariantList AppController::pendingFiles() const
{
    QVariantList files;
    const QLocale locale;
    for (const QString &path : m_pendingFiles) {
        const QFileInfo info(path);
        files.append(QVariantMap{ { "name", info.fileName() }, { "size", locale.formattedDataSize(info.size()) } });
    }
    return files;
}

void AppController::selectFiles()
{
    const QStringList paths = QFileDialog::getOpenFileNames(nullptr, tr("Select files to send"));
    bool added = false;
    for (const QString &path : paths) {
        if (!m_pendingFiles.contains(path)) {
            m_pendingFiles.append(path);
            added = true;
        }
    }
    if (added)
        emit pendingFilesChanged();
}

void AppController::clearPendingFiles()
{
    if (m_pendingFiles.isEmpty())
        return;
    m_pendingFiles.clear();
    emit pendingFilesChanged();
}

void AppController::uploadPendingFiles(int peerId)
{
    for (const QString &path : std::as_const(m_pendingFiles)) {
        const int id = m_nextTransferId++;
        const QFileInfo info(path);
        m_transfers.add(id, info.fileName(), false, peerName(peerId), info.size());
        QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, id, peerId, path] { bulk->sendFile(id, peerId, path); });
    }
    clearPendingFiles();
}

void AppController::cancelTransfer(int transferId)
{
    QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, transferId] { bulk->cancelTransfer(transferId); });
}

void AppController::openReceiveFolder()
{
    QDir().mkpath(m_receiveFolder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_receiveFolder));
}
