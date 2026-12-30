#include "AppController.h"

#include "net/BulkListener.h"
#include "net/MasterHub.h"
#include "net/SlaveSession.h"
#include "platform/Autostart.h"
#include "platform/FolderWatcher.h"
#include "platform/InputCapture.h"
#include "platform/InputInjector.h"
#include "platform/MonitorInput.h"
#include "platform/Permissions.h"
#include "platform/ScreenShare.h"
#include "platform/Screens.h"
#include "platform/VirtualDisplay.h"
#include "sync/SyncPlan.h"
#include "transfer/BulkHub.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSEngine>
#include <QKeySequence>
#include <QLocale>
#include <QNetworkInterface>
#include <QScreen>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>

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
    case ConnectError::SlaveOlder:
    case ConnectError::SlaveNewer:
        return SlaveListModel::versionAdvice(result.error);
    case ConnectError::Lost:
        return AppController::tr("The connection dropped during the test.");
    }
    return QString();
}

} // namespace

AppController::AppController(const QString &dataDir, const QString &profile, QObject *parent)
    : QObject(parent)
    , m_profile(profile)
    , m_settings(dataDir + "/settings.ini", QSettings::IniFormat)
    , m_updater(new Updater(QCoreApplication::applicationVersion(),
                            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/updates", this))
{
    s_instance = this;

    connect(m_updater, &Updater::changed, this, &AppController::updatesChanged);
    connect(m_updater, &Updater::checked, this, [this](const QDateTime &when) { m_settings.setValue("lastUpdateCheck", when); });
    connect(m_updater, &Updater::announce, this, [this](const QString &version) {
        m_settings.setValue("announcedVersion", version);
        emit updateAnnounced(tr("Floofy %1 is available. You can install it from the settings.").arg(version));
    });
    connect(m_updater, &Updater::downloaded, this, [this](const QString &path) {
        if (!m_installer.start(m_updater->release(), path)) {
            m_updater->giveBack();
            emit notify(tr("The installer could not be started."), "danger");
        }
    });
    connect(&m_installer, &InstallerRun::ended, m_updater, &Updater::giveBack);
    m_updater->start(m_settings.value("automaticUpdateChecks", false).toBool(), m_settings.value("lastUpdateCheck").toDateTime(),
                     m_settings.value("announcedVersion").toString());

    m_role = Role(m_settings.value("role", Unset).toInt());
    const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString folder = profile.isEmpty() ? "Floofy" : "Floofy-" + profile;
    m_receiveFolder = m_settings.value("receiveFolder", downloads + "/" + folder).toString();
    m_sidebarCollapsed = m_settings.value("sidebarCollapsed").toBool();
    m_sharing = m_settings.value("sharing", true).toBool();
    m_listenPort = m_settings.value("listenPort", kDefaultPort).toInt();
    m_serviceOn = m_settings.contains("slaveBulkKey");
    if (m_serviceOn) {
        m_settings.remove("slaveKey"); // left over when Floofy ended while the service was being changed
        m_serviceOutdated = ServiceControl::outdated();
    }
    m_displayInstalled = VirtualDisplay::isInstalled();
    m_slaveKey = m_settings.value("slaveKey").toString();
    m_slaves.load(m_settings);
    m_monitorShortcut = m_settings.value("monitorShortcut", "Ctrl+Alt+F10").toString();
    m_ownMonitorInput = m_settings.value("ownMonitorInput").toInt();
    m_monitorPool.setMaxThreadCount(1);
    m_screenTimer.setSingleShot(true);
    m_screenTimer.setInterval(2000);
    connect(&m_screenTimer, &QTimer::timeout, this, &AppController::refreshScreens);

    m_permissionTimer.setInterval(2000);
    connect(&m_permissionTimer, &QTimer::timeout, this, &AppController::refreshPermissions);
    refreshPermissions();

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

    connect(&m_slaves, &SlaveListModel::connectedCountChanged, this, [this] {
        updateSummary();
        updateRemoteDesktops();
    });

    // The slave page shows this PC's addresses; they change when a cable is plugged in.
    m_addressTimer.setInterval(5000);
    connect(&m_addressTimer, &QTimer::timeout, this, &AppController::refreshLocalAddresses);

    // Clipboard and files run on their own thread: disk and image work must never sit in front
    // of input on the network thread.
    m_bulk = new BulkHub;
    m_bulk->moveToThread(&m_bulkThread);
    connect(&m_bulkThread, &QThread::finished, m_bulk, &QObject::deleteLater);
    m_bulkListener = new BulkListener;
    m_bulkListener->moveToThread(&m_bulkThread);
    connect(&m_bulkThread, &QThread::finished, m_bulkListener, &QObject::deleteLater);
    connect(m_bulkListener, &BulkListener::linkReady, m_bulk, &BulkHub::adoptLink);
    connect(m_bulkListener, &BulkListener::listeningChanged, this, [this](bool, const QString &error) {
        m_bulkListenError = error;
        updateSlaveStatus();
    });
    connect(&m_clipboard, &ClipboardSync::textCopied, m_bulk, &BulkHub::sendClipboardText);
    connect(&m_clipboard, &ClipboardSync::imageCopied, m_bulk, &BulkHub::sendClipboardImage);
    connect(m_bulk, &BulkHub::clipboardReceived, &m_clipboard, &ClipboardSync::apply);
    connect(m_bulk, &BulkHub::peerReadyChanged, this, [this](int peerId, bool ready) {
        if (ready)
            m_fileTargets.insert(peerId);
        else
            m_fileTargets.remove(peerId);
        emit fileTargetsChanged();
        // A slave knows its sync pairs only while the master that defines them is connected.
        if (!ready && m_role == Slave) {
            m_syncPairs.reset({});
            applySync();
        }
        refreshSyncPeers();
    });
    connect(m_bulk, &BulkHub::syncPairsReceived, this, &AppController::onSyncPairs);
    connect(m_bulk, &BulkHub::syncStatusChanged, this, [this](const QString &id, const SyncStatus &status) {
        m_syncPairs.setStatus(id, status);
        // The first pass that completes settles which way the pair goes: from then on files are
        // replaced and deleted without asking. Not if the pair was changed just as it ended.
        const SyncPairEntry *entry = m_syncPairs.find(id);
        if (m_role == Master && entry && status.state == SyncStatus::Done && !entry->synced
            && status.pair == entry->definition()) {
            SyncPairEntry synced = *entry;
            synced.synced = true;
            m_syncPairs.update(synced);
            m_syncPairs.save(m_settings);
            applySync();
        }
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

    connect(&m_service, &ServiceControl::finished, this, &AppController::onServiceTaskFinished);
    connect(&m_service, &ServiceControl::statusChanged, this,
            [this](bool reachable, bool listening, const QString &error, const QString &master, bool viewing) {
        if (m_role != Slave)
            return;
        m_serviceReachable = reachable;
        setSlaveState(listening, error, master);
        setViewed(viewing);
    });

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
    m_monitorPool.waitForDone();
    s_instance = nullptr;
}

AppController *AppController::instance()
{
    return s_instance;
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
    QMetaObject::invokeMethod(m_bulkListener, &BulkListener::stop);
    QMetaObject::invokeMethod(m_bulk, &BulkHub::disconnectAll);
    m_service.leave();
    if (m_shownSlave != 0)
        returnMonitor();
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
        delete m_share;
        m_share = nullptr;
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
    m_listenError.clear();
    m_bulkListenError.clear();
    m_serviceReachable = false;
    m_masterAddress.clear();
    m_viewed = false;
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
                QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, id, address = entry->address, port = entry->status.bulkPort,
                                                   key = bulkKey(keyFor(entry->key))] { bulk->connectPeer(id, address, port, key); });
            } else {
                QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, id] { bulk->disconnectPeer(id); });
            }
            emit slaveConnectedChanged(id, connected);
            // The keyboard and mouse are back on this PC already; the monitor follows.
            if (!connected && id == m_shownSlave)
                returnMonitor();
        });
        connect(m_capture, &InputCapture::monitorShortcut, this, &AppController::toggleMonitor);
        connect(m_capture, &InputCapture::activeChanged, this, [this](int slaveId) {
            m_activeSlave = slaveId;
            emit activeSlaveChanged();
            updateSummary();
        });
        applyLayout();
        applyShortcut();
        applyMaster();
        // A master takes no orders from another one. The service starts with Windows, so it is
        // told every time.
        if (m_serviceOn)
            m_service.follow(false);
    } else if (m_role == Slave && m_serviceOn) {
        refreshLocalAddresses();
        m_addressTimer.start();
        applySlave();
    } else if (m_role == Slave) {
        m_slave = new SlaveSession;
        m_share = new ScreenShare(m_slave);
        connect(m_share, &ScreenShare::viewingChanged, this, &AppController::setViewed);
        m_slave->moveToThread(&m_netThread);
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
            setSlaveState(listening, error, m_masterAddress);
        });
        connect(m_slave, &SlaveSession::masterChanged, this, [this](bool connected, const QString &address) {
            setSlaveState(m_listening, m_listenError, connected ? address : QString());
        });
        refreshLocalAddresses();
        m_addressTimer.start();
        applySlave();
    }

    // The master's sync pairs are its own; a slave's arrive once the master connects.
    m_syncPairs.setMaster(m_role == Master);
    if (m_role == Master)
        m_syncPairs.load(m_settings);
    else
        m_syncPairs.reset({});
    refreshSyncPeers();
    applySync();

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
    const quint16 bulkPort = quint16(m_listenPort + kBulkPortOffset);
    if (m_role == Slave && m_serviceOn) {
        // The service takes the master's input; clipboard and files stay here.
        SecretKey key{};
        const QByteArray stored = QByteArray::fromHex(m_settings.value("slaveBulkKey").toByteArray());
        std::copy_n(stored.cbegin(), qMin(stored.size(), qsizetype(key.size())), key.begin());
        QMetaObject::invokeMethod(m_bulkListener, [listener = m_bulkListener, bulkPort, key] { listener->listen(bulkPort, key); });
        m_service.follow(true);
        return;
    }
    if (!m_slave)
        return;
    if (m_slaveKey.isEmpty()) {
        // Without a key anyone on the network could take control, so do not listen at all.
        QMetaObject::invokeMethod(m_slave, [slave = m_slave] { slave->stop(); });
        QMetaObject::invokeMethod(m_bulkListener, &BulkListener::stop);
        m_listening = false;
        m_listenError.clear();
        updateSlaveStatus();
        return;
    }
    const SecretKey key = keyFor(m_slaveKey);
    const quint16 port = quint16(m_listenPort);
    const QSize screen = Screens::desktop().size();
    QMetaObject::invokeMethod(m_slave, [slave = m_slave, port, key, screen, bulkPort] { slave->listen(port, key, screen, bulkPort); });
    QMetaObject::invokeMethod(m_bulkListener, [listener = m_bulkListener, bulkPort, key = bulkKey(key)] { listener->listen(bulkPort, key); });
}

// How this slave is doing, from its own session or from the service.
void AppController::setSlaveState(bool listening, const QString &error, const QString &master)
{
    m_listening = listening;
    m_listenError = error;
    if (!m_masterAddress.isEmpty() && master.isEmpty())
        QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk] { bulk->disconnectPeer(BulkHub::kMasterPeer); });
    m_masterAddress = master;
    updateSlaveStatus();
}

void AppController::turnOnService(int port, const QString &key)
{
    if (serviceBusy() || key.isEmpty() || port < 1 || port > 65535 - kBulkPortOffset)
        return;
    m_serviceTask = ServiceTask::TurnOn;
    m_newPort = port;
    m_newKey = key;
    // The service reads them from the settings file: any program could read a command line.
    m_settings.setValue("listenPort", port);
    m_settings.setValue("slaveKey", key);
    m_settings.sync();
    m_service.install(m_settings.fileName());
    emit serviceChanged();
}

void AppController::updateService()
{
    if (serviceBusy())
        return;
    m_serviceTask = ServiceTask::Update;
    m_service.install(QString());
    emit serviceChanged();
}

void AppController::turnOffService()
{
    if (serviceBusy())
        return;
    m_serviceTask = ServiceTask::TurnOff;
    m_service.uninstall();
    emit serviceChanged();
}

void AppController::turnOnDisplay()
{
    if (serviceBusy())
        return;
    m_serviceTask = ServiceTask::TurnOnDisplay;
    m_service.installDisplay();
    emit serviceChanged();
}

void AppController::turnOffDisplay()
{
    if (serviceBusy())
        return;
    m_serviceTask = ServiceTask::TurnOffDisplay;
    m_service.uninstallDisplay();
    emit serviceChanged();
}

void AppController::onServiceTaskFinished(bool ok, const QString &error)
{
    const ServiceTask task = m_serviceTask;
    m_serviceTask = ServiceTask::None;
    if (task == ServiceTask::TurnOnDisplay || task == ServiceTask::TurnOffDisplay) {
        m_displayInstalled = VirtualDisplay::isInstalled();
        if (!ok)
            emit notify(tr("The virtual display was not changed: %1").arg(error), "danger");
        else if (task == ServiceTask::TurnOnDisplay && !m_displayInstalled)
            emit notify(tr("The virtual display is installed, but Windows did not start it."), "danger");
        emit serviceChanged();
        return;
    }
    if (task == ServiceTask::TurnOn && ok) {
        // From here on only the service has the key. Any program of this user can read this file,
        // and with the key it could control what runs as administrator.
        m_settings.setValue("slaveBulkKey", QByteArray(reinterpret_cast<const char *>(bulkKey(keyFor(m_newKey)).data()),
                                                       qsizetype(SecretKey().size())).toHex());
        m_settings.remove("slaveKey");
        m_listenPort = m_newPort;
        m_slaveKey.clear();
        m_serviceOn = true;
    } else if (task == ServiceTask::TurnOn) {
        m_settings.setValue("listenPort", m_listenPort);
        if (m_serviceOn)
            m_settings.remove("slaveKey");
        else
            m_settings.setValue("slaveKey", m_slaveKey);
    } else if (task == ServiceTask::TurnOff && ok) {
        m_settings.remove("slaveBulkKey");
        m_serviceOn = false;
    }
    m_settings.sync();
    m_newKey.clear();
    m_serviceOutdated = m_serviceOn && ServiceControl::outdated();
    if (ok && task != ServiceTask::Update) {
        applyRole();
        emit slaveSettingsChanged();
    }
    if (!ok)
        emit notify(tr("The service was not changed: %1").arg(error), "danger");
    emit serviceChanged();
}

void AppController::setSidebarCollapsed(bool collapsed)
{
    if (collapsed == m_sidebarCollapsed)
        return;
    m_sidebarCollapsed = collapsed;
    m_settings.setValue("sidebarCollapsed", collapsed);
    emit sidebarCollapsedChanged();
}

void AppController::minimize(QWindow *window)
{
    window->setWindowStates(window->windowStates() | Qt::WindowMinimized);
}

QString AppController::version() const
{
    return QCoreApplication::applicationVersion();
}

void AppController::setAutomaticUpdateChecks(bool automatic)
{
    if (automatic == m_updater->automatic())
        return;
    m_settings.setValue("automaticUpdateChecks", automatic);
    m_updater->setAutomatic(automatic);
    emit updatesChanged();
}

bool AppController::updateBusy() const
{
    const Updater::State state = m_updater->state();
    return state == Updater::Checking || state == Updater::Downloading || state == Updater::Downloaded;
}

// The installer's own files are there only when it has put Floofy here.
bool AppController::updateByHand() const
{
    static const bool installed = QFile::exists(QCoreApplication::applicationDirPath() + "/unins000.exe");
    return !installed || m_updater->release().installer.isEmpty();
}

QString AppController::updateStatus() const
{
    if (version().isEmpty())
        return tr("This is a development build, which has no updates.");
    switch (m_updater->problem()) {
    case Updater::None: break;
    case Updater::Unreachable: return tr("GitHub could not be reached. Is this PC connected to the internet?");
    case Updater::BadAnswer: return tr("GitHub gave an unexpected answer. Try again later.");
    case Updater::BadDownload: return tr("What was downloaded is not the installer of this release, so it was deleted. Try again later.");
    case Updater::NotWritten: return tr("The installer could not be saved. Is the disk full?");
    }
    switch (m_updater->state()) {
    case Updater::Idle: return QString();
    case Updater::Checking: return tr("Checking\u2026");
    case Updater::UpToDate: return tr("This is the latest version.");
    case Updater::Available: {
        const QString text = tr("Version %1 is available.").arg(m_updater->release().version);
        // The other way round this PC might not reach them until someone has updated them there.
        return m_role == Master && m_slaves.count() > 0
            ? text + " " + tr("Update your slaves first: with different versions they may not connect.") : text;
    }
    case Updater::Downloading: return tr("Downloading version %1: %2 %").arg(m_updater->release().version).arg(m_updater->percent());
    case Updater::Downloaded: return tr("Installing. Floofy closes and opens again.");
    }
    return QString();
}

void AppController::checkForUpdates()
{
    m_updater->check();
}

void AppController::installUpdate()
{
    if (!updateAvailable())
        return;
    if (updateByHand())
        QDesktopServices::openUrl(m_updater->release().page);
    else
        m_updater->download();
}

bool AppController::startsWithWindows() const
{
    return Autostart::isOn(m_profile);
}

void AppController::setStartsWithWindows(bool on)
{
    if (!Autostart::set(m_profile, on))
        emit notify(tr("The change could not be made."), "danger");
    emit startsWithWindowsChanged();
}

void AppController::refreshPermissions()
{
    const bool input = Permissions::has(Permissions::Input);
    const bool screen = Permissions::has(Permissions::Screen);
    if (input && screen)
        m_permissionTimer.stop();
    else if (!m_permissionTimer.isActive())
        m_permissionTimer.start();
    if (input == m_inputAllowed && screen == m_screenAllowed)
        return;
    m_inputAllowed = input;
    m_screenAllowed = screen;
    emit permissionsChanged();
}

void AppController::allowInput()
{
    Permissions::request(Permissions::Input);
}

void AppController::allowScreen()
{
    Permissions::request(Permissions::Screen);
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

int AppController::saveSlave(int id, const QString &name, const QString &address, int port, const QString &key,
                             int connection, int monitorInput, int viewMode)
{
    SlaveEntry entry;
    if (const SlaveEntry *existing = m_slaves.find(id))
        entry = *existing;
    entry.name = name.trimmed();
    entry.address = address.trimmed();
    entry.port = quint16(port);
    entry.key = key;
    entry.connection = Connection(connection);
    entry.monitorInput = monitorInput;
    entry.viewMode = viewMode;
    if (entry.id == 0) {
        // A new slave starts to the right of everything; drag it in the layout view to move it.
        const QRect bounds = layoutBounds();
        entry.position = QPoint(bounds.x() + bounds.width(), m_monitors.value(0).y());
        entry.id = m_slaves.add(entry);
    } else {
        m_slaves.update(entry);
    }
    // The monitor is shared with one slave at most: the last one it was turned on for.
    const QList<SlaveEntry> entries = m_slaves.entries();
    for (SlaveEntry other : entries) {
        if (entry.connection == Connection::MonitorSwitch && other.connection == Connection::MonitorSwitch
            && other.id != entry.id) {
            other.connection = Connection::Beside;
            m_slaves.update(other);
        }
    }
    const SlaveEntry *sharing = m_slaves.sharingMonitor();
    if (m_shownSlave != 0 && (!sharing || sharing->id != m_shownSlave))
        returnMonitor();
    normalizeLayout();
    m_slaves.save(m_settings);
    refreshSyncPeers(); // its name may have changed
    applyLayout();
    applyMaster();
    updateRemoteDesktops();
    return entry.id;
}

void AppController::removeSlave(int id)
{
    m_slaves.remove(id);
    m_slaves.save(m_settings);
    m_syncPairs.removePeer(id);
    m_syncPairs.save(m_settings);
    applySync();
    normalizeLayout();
    applyLayout();
    applyMaster();
    updateRemoteDesktops();
}

void AppController::openRemoteDesktop(int id)
{
    const SlaveEntry *entry = m_slaves.find(id);
    if (entry && entry->connection == Connection::RemoteDesktop)
        emit remoteDesktopRequested(id);
}

std::optional<SlaveConfig> AppController::connectedSlave(int id) const
{
    const SlaveEntry *entry = m_slaves.find(id);
    if (!entry || entry->status.state != SlaveStatus::Connected)
        return std::nullopt;
    return SlaveConfig{ id, entry->address, entry->port, m_keys.value(entry->key) };
}

double AppController::roundTripMs(int id) const
{
    const SlaveEntry *entry = m_slaves.find(id);
    return entry ? entry->status.rttMs : 0;
}

void AppController::sendInput(const OutEvent &event)
{
    if (m_hub && m_queue.push(event))
        QMetaObject::invokeMethod(m_hub, &MasterHub::flush, Qt::QueuedConnection);
}

void AppController::setRemoteFocus(int id, bool focused)
{
    // Between two screens, the news from the one that lost it may come last.
    if (!focused && id != m_remoteFocus)
        return;
    m_remoteFocus = focused ? id : 0;
    if (m_capture)
        m_capture->setRemote(m_remoteFocus);
}

void AppController::updateRemoteDesktops()
{
    QList<QPair<int, QString>> slaves;
    for (const SlaveEntry &entry : m_slaves.entries()) {
        if (entry.connection == Connection::RemoteDesktop && entry.status.state == SlaveStatus::Connected)
            slaves.append({ entry.id, entry.name });
    }
    emit remoteDesktopsChanged(slaves);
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
    for (const SlaveEntry &entry : m_slaves.entries()) {
        if (entry.connection == Connection::Beside)
            bounds |= QRect(entry.position, entry.screen);
    }
    return bounds;
}

void AppController::moveSlave(int id, int x, int y)
{
    const SlaveEntry *existing = m_slaves.find(id);
    if (!existing)
        return;
    QList<QRect> others = m_monitors;
    for (const SlaveEntry &entry : m_slaves.entries()) {
        if (entry.id != id && entry.connection == Connection::Beside)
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
    // While the shared monitor shows a slave, and for a moment after it comes back, Windows may
    // report this PC's display as gone or smaller. The layout must not follow that.
    if (m_shownSlave != 0 || m_screenTimer.isActive())
        return;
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
        if (entry.connection != Connection::Beside)
            continue; // it keeps its old place for when it no longer does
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
        // Windows puts the main display at 0,0.
        const QRect mainDisplay = m_monitors.value(layout.monitorAt(QPoint(0, 0)));
        for (const SlaveEntry &entry : m_slaves.entries()) {
            if (entry.connection == Connection::Beside)
                layout.slaves.append(SlaveScreen{ entry.id, QRect(entry.position, entry.screen) });
            else if (entry.connection == Connection::MonitorSwitch && mainDisplay.isValid())
                layout.slaves.append(SlaveScreen{ entry.id, mainDisplay, true, entry.screen });
        }
        m_capture->setLayout(layout);
    }
    emit layoutChanged();
}

QString AppController::sharedSlaveName() const
{
    const SlaveEntry *entry = m_slaves.sharingMonitor();
    return entry ? entry->name : QString();
}

QString AppController::monitorShortcut() const
{
    QString text = m_monitorShortcut;
    return text.replace("Meta", "Win"); // Qt's name for that key
}

bool AppController::recordMonitorShortcut(int key, int modifiers)
{
    const QString text = QKeySequence(modifiers | key).toString(QKeySequence::PortableText);
    if (!Shortcut::parse(text))
        return false;
    m_monitorShortcut = text;
    m_settings.setValue("monitorShortcut", text);
    applyShortcut();
    emit monitorShortcutChanged();
    return true;
}

void AppController::applyShortcut()
{
    if (m_capture)
        m_capture->setShortcut(Shortcut::parse(m_monitorShortcut).value_or(Shortcut()));
}

// Switches the shared monitor to the other PC. The keyboard and mouse follow once it has
// accepted, so they never go to a PC the user cannot see.
void AppController::toggleMonitor()
{
    const SlaveEntry *entry = m_slaves.sharingMonitor();
    if (!entry || m_switchingMonitor)
        return;
    m_switchingMonitor = true;
    m_monitorPool.start([this, id = entry->id, slaveInput = entry->monitorInput, knownInput = m_ownMonitorInput,
                         slaveShown = m_shownSlave != 0] {
        // Its own buttons may have switched the monitor meanwhile, so ask it what it shows.
        const std::optional<int> input = MonitorInput::current();
        const bool toSlave = input ? *input != slaveInput : !slaveShown;
        const int ownInput = toSlave && input ? *input : knownInput;
        // Without this PC's own input there would be no way back.
        const bool ok = ownInput != 0 && MonitorInput::set(toSlave ? slaveInput : ownInput);
        QMetaObject::invokeMethod(this, [this, target = toSlave ? id : 0, ownInput, ok] {
            onMonitorSwitched(target, ownInput, ok);
        });
    });
}

void AppController::onMonitorSwitched(int slaveId, int ownInput, bool ok)
{
    m_switchingMonitor = false;
    if (!ok) {
        emit monitorSwitchFailed(tr("The monitor did not switch. Check that DDC/CI is turned on in its menu."));
        return;
    }
    m_ownMonitorInput = ownInput;
    m_settings.setValue("ownMonitorInput", ownInput);
    setShownSlave(slaveId);
    const SlaveEntry *entry = m_slaves.find(slaveId);
    if (slaveId != 0 && (!entry || entry->status.state != SlaveStatus::Connected))
        returnMonitor(); // it went away in the meantime
    else if (m_capture)
        m_capture->showSlave(slaveId);
}

// The slave on the shared monitor is gone, so the monitor goes back to this PC.
void AppController::returnMonitor()
{
    m_monitorPool.start([this, ownInput = m_ownMonitorInput] {
        if (!MonitorInput::set(ownInput)) {
            QMetaObject::invokeMethod(this, [this] {
                emit monitorSwitchFailed(tr("The monitor did not switch back to this PC. Use the monitor's own buttons."));
            });
        }
    });
    setShownSlave(0);
}

void AppController::setShownSlave(int slaveId)
{
    if (slaveId == 0 && m_shownSlave != 0)
        m_screenTimer.start();
    m_shownSlave = slaveId;
}

QVariantMap AppController::slaveDetails(int id) const
{
    const SlaveEntry *entry = m_slaves.find(id);
    if (!entry)
        return {};
    return { { "name", entry->name }, { "address", entry->address }, { "port", entry->port }, { "key", entry->key },
             { "connection", int(entry->connection) }, { "monitorInput", entry->monitorInput },
             { "viewMode", entry->viewMode } };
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
    if (port == m_listenPort || port < 1 || port > 65535 - kBulkPortOffset)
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
    } else if (m_serviceOn && !m_serviceReachable) {
        text = tr("Waiting for the Floofy service");
        tone = "warning";
    } else if (!m_serviceOn && m_slaveKey.isEmpty()) {
        text = tr("Set a key to start listening");
        tone = "warning";
    } else if (!m_listening) {
        text = m_listenError.isEmpty() ? tr("Starting") : tr("Cannot listen on port %1: %2").arg(m_listenPort).arg(m_listenError);
        tone = m_listenError.isEmpty() ? "neutral" : "danger";
    } else if (!m_bulkListenError.isEmpty()) {
        text = tr("No clipboard and files, cannot listen on port %1: %2").arg(m_listenPort + kBulkPortOffset).arg(m_bulkListenError);
        tone = "danger";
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
        emit summaryChanged(m_viewed ? 2 : m_masterAddress.isEmpty() ? 0 : 1,
                            m_viewed ? tr("The master is viewing this screen") : m_slaveStatus);
    } else {
        emit summaryChanged(0, QString());
    }
}

void AppController::setViewed(bool viewed)
{
    if (viewed == m_viewed)
        return;
    m_viewed = viewed;
    updateSummary();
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

QString AppController::pickFolder(const QString &current)
{
    return QDir::toNativeSeparators(QFileDialog::getExistingDirectory(nullptr, tr("Folder to sync"), current));
}

// A folder can belong to one pair only: two pairs over the same files would undo each other.
QString AppController::syncFolderConflict(const QString &id, const QString &folder) const
{
    for (const SyncPairEntry &entry : m_syncPairs.entries()) {
        if (entry.id != id && !entry.folder.isEmpty() && foldersOverlap(entry.folder, QDir::fromNativeSeparators(folder)))
            return tr("%1 already syncs this folder, or one inside or around it.").arg(entry.name);
    }
    return QString();
}

void AppController::saveSyncPair(const QString &id, const QString &name, int slaveId, bool toSlave,
                                 bool automatic, bool deleteExtras, const QString &shownFolder)
{
    const QString folder = QDir::fromNativeSeparators(shownFolder);
    if (folder.isEmpty() || !syncFolderConflict(id, folder).isEmpty())
        return;

    SyncPairEntry entry;
    if (const SyncPairEntry *existing = m_syncPairs.find(id))
        entry = *existing;
    // Another slave, direction or folder, or deleting turned on: the first pass asks again before
    // it replaces or deletes files.
    if (entry.peerId != slaveId)
        entry.remoteFolder.clear();
    const bool otherFolders = entry.peerId != slaveId || entry.toSlave != toSlave || entry.folder != folder;
    if (otherFolders || entry.deleteExtras != deleteExtras)
        entry.status = SyncStatus();
    if (otherFolders || (deleteExtras && !entry.deleteExtras))
        entry.synced = false;
    entry.name = name.trimmed();
    entry.peerId = slaveId;
    entry.toSlave = toSlave;
    entry.automatic = automatic;
    entry.deleteExtras = deleteExtras;
    entry.folder = folder;
    if (entry.id.isEmpty()) {
        entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_syncPairs.add(entry);
    } else {
        m_syncPairs.update(entry);
    }
    m_syncPairs.save(m_settings);
    refreshSyncPeers();
    applySync();
}

void AppController::removeSyncPair(const QString &id)
{
    m_syncPairs.remove(id);
    m_syncPairs.save(m_settings);
    applySync();
}

QVariantMap AppController::syncPairDetails(const QString &id) const
{
    const SyncPairEntry *entry = m_syncPairs.find(id);
    if (!entry)
        return {};
    return { { "name", entry->name }, { "slaveId", entry->peerId }, { "toSlave", entry->toSlave },
             { "automatic", entry->automatic }, { "deleteExtras", entry->deleteExtras },
             { "folder", QDir::toNativeSeparators(entry->folder) } };
}

void AppController::chooseSyncFolder(const QString &id)
{
    const SyncPairEntry *current = m_syncPairs.find(id);
    if (!current)
        return;
    const QString folder = QDir::fromNativeSeparators(pickFolder(current->folder));
    // The picker ran its own event loop; the master may have gone or changed the pair meanwhile.
    const SyncPairEntry *existing = m_syncPairs.find(id);
    if (folder.isEmpty() || !existing || folder == existing->folder)
        return;
    const QString conflict = syncFolderConflict(id, folder);
    if (!conflict.isEmpty()) {
        emit notify(conflict, "danger");
        return;
    }
    SyncPairEntry entry = *existing;
    entry.folder = folder;
    entry.status = SyncStatus(); // it was about the old folder
    m_syncPairs.update(entry);
    m_settings.setValue("syncFolders/" + id, folder);
    applySync();
}

void AppController::syncNow(const QString &id, bool confirmed)
{
    const quint8 flags = confirmed ? SyncFlag::Confirmed : 0;
    QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, id, flags] { bulk->startSync(id, flags); });
}

// The other PC's view of the pairs arrived. A slave takes the master's definitions and adds
// its own folders; the master notes the folder its slave chose for each.
void AppController::onSyncPairs(int peerId, const QList<SyncPair> &pairs)
{
    if (m_role == Slave) {
        QList<SyncPairEntry> entries;
        for (const SyncPair &pair : pairs) {
            SyncPairEntry entry;
            entry.id = pair.id;
            entry.name = pair.name;
            entry.peerId = BulkHub::kMasterPeer;
            entry.toSlave = pair.toSlave;
            entry.automatic = pair.automatic;
            entry.synced = pair.synced;
            entry.deleteExtras = pair.deleteExtras;
            entry.folder = m_settings.value("syncFolders/" + pair.id).toString();
            entry.remoteFolder = pair.folder;
            entries.append(entry);
        }
        m_syncPairs.reset(entries);
    } else {
        bool changed = false;
        for (const SyncPair &pair : pairs) {
            const SyncPairEntry *existing = m_syncPairs.find(pair.id);
            if (!existing || existing->peerId != peerId || existing->remoteFolder == pair.folder)
                continue;
            SyncPairEntry entry = *existing;
            entry.remoteFolder = pair.folder;
            entry.synced = false; // another folder: the first pass asks before it replaces or deletes files
            entry.status = SyncStatus();
            m_syncPairs.update(entry);
            changed = true;
        }
        if (!changed)
            return;
        m_syncPairs.save(m_settings);
    }
    refreshSyncPeers();
    applySync();
}

// Hands the pairs to the bulk thread and watches the folders that sync by themselves.
void AppController::applySync()
{
    QList<SyncPairConfig> configs;
    QHash<QString, QString> watched; // pair id -> this PC's folder
    for (const SyncPairEntry &entry : m_syncPairs.entries()) {
        configs.append({ entry.definition(), entry.peerId, entry.remoteFolder });
        const bool source = entry.toSlave == (m_role == Master);
        if (entry.automatic && source && !entry.folder.isEmpty())
            watched.insert(entry.id, entry.folder);
    }
    QMetaObject::invokeMethod(m_bulk, [bulk = m_bulk, configs] { bulk->setSyncPairs(configs); });

    for (auto it = m_watchers.begin(); it != m_watchers.end();) {
        if (watched.value(it.key()) == it.value()->folder()) {
            watched.remove(it.key()); // already watched
            ++it;
        } else {
            delete it.value();
            it = m_watchers.erase(it);
        }
    }
    for (auto it = watched.cbegin(); it != watched.cend(); ++it) {
        auto *watcher = new FolderWatcher(it.value(), this);
        connect(watcher, &FolderWatcher::changed, this, [this, id = it.key()] { syncNow(id, false); });
        m_watchers.insert(it.key(), watcher);
    }
}

// The Sync page shows the PC on the other end of each pair by name, and whether it is reachable.
void AppController::refreshSyncPeers()
{
    QSet<int> peers;
    for (const SyncPairEntry &entry : m_syncPairs.entries())
        peers.insert(entry.peerId);
    for (int peerId : std::as_const(peers))
        m_syncPairs.setPeer(peerId, peerName(peerId), m_fileTargets.contains(peerId));
}
