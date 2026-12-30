#pragma once

#include "ClipboardSync.h"
#include "SlaveListModel.h"
#include "SyncListModel.h"
#include "TransferModel.h"
#include "core/OutQueue.h"
#include "core/SecureChannel.h"
#include "net/Updater.h"
#include "platform/InstallerRun.h"
#include "platform/ServiceControl.h"

#include <QHash>
#include <QObject>
#include <QRect>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

#include <optional>

class QQmlEngine;
class QJSEngine;

namespace floofy {
class BulkHub;
class BulkListener;
class MasterHub;
class SlaveSession;
}
class FolderWatcher;
class InputCapture;
class InputInjector;
class ScreenShare;

// The one object QML talks to (singleton "App"): role, settings and live status. It owns the
// network thread and whatever runs there for the current role.
class AppController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(App)
    QML_SINGLETON

    Q_PROPERTY(Role role READ role WRITE setRole NOTIFY roleChanged)
    Q_PROPERTY(QString receiveFolder READ receiveFolder NOTIFY receiveFolderChanged)
    Q_PROPERTY(bool sidebarCollapsed READ sidebarCollapsed WRITE setSidebarCollapsed NOTIFY sidebarCollapsedChanged)

    // Files: the transfers, and the PCs a file can be sent to right now as {id, name}.
    Q_PROPERTY(TransferModel *transfers READ transfers CONSTANT)
    Q_PROPERTY(QVariantList fileTargets READ fileTargets NOTIFY fileTargetsChanged)
    // Files picked but not sent yet, as {name, size}. Nothing leaves this PC before Upload.
    Q_PROPERTY(QVariantList pendingFiles READ pendingFiles NOTIFY pendingFilesChanged)

    // Folder sync: the pairs this PC takes part in. The master defines them; a slave sees the
    // ones the connected master defined for it and adds its own folder to each.
    Q_PROPERTY(SyncListModel *syncPairs READ syncPairs CONSTANT)

    // This Floofy and newer ones. GitHub is only asked by checkForUpdates() and, while
    // automaticUpdateChecks is on, once a day.
    Q_PROPERTY(QString version READ version CONSTANT) // empty: a development build
    Q_PROPERTY(bool automaticUpdateChecks READ automaticUpdateChecks WRITE setAutomaticUpdateChecks NOTIFY updatesChanged)
    Q_PROPERTY(QString updateStatus READ updateStatus NOTIFY updatesChanged)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY updatesChanged)
    Q_PROPERTY(bool updateBusy READ updateBusy NOTIFY updatesChanged) // checking, downloading or installing
    // It cannot be installed from here, only downloaded in a browser: this Floofy was not installed.
    Q_PROPERTY(bool updateByHand READ updateByHand NOTIFY updatesChanged)
    Q_PROPERTY(bool startsWithWindows READ startsWithWindows WRITE setStartsWithWindows NOTIFY startsWithWindowsChanged)

    // Whether macOS lets Floofy see and make input, and capture the screen; see Permissions.h.
    Q_PROPERTY(bool inputAllowed READ inputAllowed NOTIFY permissionsChanged)
    Q_PROPERTY(bool screenAllowed READ screenAllowed NOTIFY permissionsChanged)

    // Master
    Q_PROPERTY(SlaveListModel *slaves READ slaves CONSTANT)
    Q_PROPERTY(bool sharing READ sharing WRITE setSharing NOTIFY sharingChanged)
    Q_PROPERTY(bool testing READ testing NOTIFY testingChanged)
    // The layout view: this PC's monitors as {x, y, width, height}; the slaves' screens come
    // from the slaves model; layoutBounds is the rectangle around all of them.
    Q_PROPERTY(QVariantList monitors READ monitors NOTIFY layoutChanged)
    Q_PROPERTY(QRectF layoutBounds READ layoutBoundsF NOTIFY layoutChanged)
    Q_PROPERTY(int activeSlave READ activeSlave NOTIFY activeSlaveChanged) // 0: this PC has control
    // The slave on another input of this PC's main display, or empty. The shortcut switches the
    // monitor, keyboard and mouse between the two.
    Q_PROPERTY(QString sharedSlaveName READ sharedSlaveName NOTIFY layoutChanged)
    Q_PROPERTY(QString monitorShortcut READ monitorShortcut NOTIFY monitorShortcutChanged)

    // Slave
    Q_PROPERTY(int listenPort READ listenPort WRITE setListenPort NOTIFY slaveSettingsChanged)
    Q_PROPERTY(QString slaveKey READ slaveKey WRITE setSlaveKey NOTIFY slaveSettingsChanged)
    Q_PROPERTY(QStringList localAddresses READ localAddresses NOTIFY localAddressesChanged)
    Q_PROPERTY(QString slaveStatus READ slaveStatus NOTIFY slaveStatusChanged)
    Q_PROPERTY(QString slaveStatusTone READ slaveStatusTone NOTIFY slaveStatusChanged)
    // The Windows service that gives the master control over programs that run as administrator.
    // While it is on it holds the key, and slaveKey is empty.
    Q_PROPERTY(bool serviceOn READ serviceOn NOTIFY serviceChanged)
    Q_PROPERTY(bool serviceOutdated READ serviceOutdated NOTIFY serviceChanged) // Floofy was updated, the service not yet
    Q_PROPERTY(bool serviceBusy READ serviceBusy NOTIFY serviceChanged) // or the virtual display; one at a time
    // The driver that lets a slave's desktop take the size of the master's window.
    Q_PROPERTY(bool displayInstalled READ displayInstalled NOTIFY serviceChanged)

public:
    enum Role { Unset, Master, Slave };
    Q_ENUM(Role)

    // dataDir holds settings.ini; profile is the --profile name ("" for the default one).
    AppController(const QString &dataDir, const QString &profile, QObject *parent = nullptr);
    ~AppController() override;

    // QML takes the instance made in main() instead of constructing its own.
    static AppController *create(QQmlEngine *, QJSEngine *);

    Role role() const { return m_role; }
    void setRole(Role role);

    QString receiveFolder() const { return m_receiveFolder; }
    Q_INVOKABLE void chooseReceiveFolder();
    Q_INVOKABLE void openReceiveFolder();

    bool sidebarCollapsed() const { return m_sidebarCollapsed; }
    void setSidebarCollapsed(bool collapsed);
    // Unlike showMinimized(), a window that fills the display does so again afterwards.
    Q_INVOKABLE void minimize(QWindow *window);

    QString version() const;
    bool automaticUpdateChecks() const { return m_updater->automatic(); }
    void setAutomaticUpdateChecks(bool automatic);
    QString updateStatus() const;
    bool updateAvailable() const { return m_updater->state() == floofy::Updater::Available; }
    bool updateBusy() const;
    bool updateByHand() const;
    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void installUpdate(); // or opens its page, see updateByHand
    bool startsWithWindows() const;
    void setStartsWithWindows(bool on);

    bool inputAllowed() const { return m_inputAllowed; }
    bool screenAllowed() const { return m_screenAllowed; }
    // Have the system ask the user, or show where to allow it.
    Q_INVOKABLE void allowInput();
    Q_INVOKABLE void allowScreen();

    TransferModel *transfers() { return &m_transfers; }
    QVariantList fileTargets() const;
    QVariantList pendingFiles() const;
    // Opens the file picker and adds what is chosen to the pending files.
    Q_INVOKABLE void selectFiles();
    Q_INVOKABLE void clearPendingFiles();
    // Sends the pending files to that PC (a slave's id, or 0 for the master).
    Q_INVOKABLE void uploadPendingFiles(int peerId);
    Q_INVOKABLE void cancelTransfer(int transferId);

    SyncListModel *syncPairs() { return &m_syncPairs; }
    // Opens the folder picker. The folder as Windows writes it; empty when it is cancelled.
    Q_INVOKABLE QString pickFolder(const QString &current);
    // Why that folder cannot be this PC's folder of the pair (empty id: a new pair), or nothing.
    Q_INVOKABLE QString syncFolderConflict(const QString &id, const QString &folder) const;
    // Master: adds a pair (empty id) or changes one. deleteExtras: every pass also moves what the
    // source does not have to the Recycle Bin.
    Q_INVOKABLE void saveSyncPair(const QString &id, const QString &name, int slaveId, bool toSlave,
                                  bool automatic, bool deleteExtras, const QString &folder);
    Q_INVOKABLE void removeSyncPair(const QString &id);
    Q_INVOKABLE QVariantMap syncPairDetails(const QString &id) const; // name, slaveId, toSlave, automatic, deleteExtras, folder
    // Slave: picks this PC's folder for a pair.
    Q_INVOKABLE void chooseSyncFolder(const QString &id);
    // confirmed: the user agreed to the files the held pass would replace and delete.
    Q_INVOKABLE void syncNow(const QString &id, bool confirmed);

    SlaveListModel *slaves() { return &m_slaves; }
    bool sharing() const { return m_sharing; }
    void setSharing(bool sharing);
    bool testing() const { return m_testing; }

    // id 0 adds a slave; otherwise the slave with that id is changed. Returns the id.
    // connection: a Connection. monitorInput: for MonitorSwitch, its input (MCCS code) on this
    // PC's main display. viewMode: for RemoteDesktop, the RemoteScreen.Mode it is shown in at first.
    Q_INVOKABLE int saveSlave(int id, const QString &name, const QString &address, int port, const QString &key,
                              int connection, int monitorInput, int viewMode);
    Q_INVOKABLE void removeSlave(int id);
    Q_INVOKABLE QVariantMap slaveDetails(int id) const; // what saveSlave() takes, by those names
    // One connection attempt; the outcome arrives through testFinished().
    Q_INVOKABLE void test(const QString &address, int port, const QString &key);
    Q_INVOKABLE void testSlave(int id);

    // Goes to that slave's screen in the main window, also while the slave is away.
    Q_INVOKABLE void openRemoteDesktop(int id);
    // For RemoteScreen: how to reach the slave, or nothing while it is not connected; see
    // slaveConnectedChanged().
    std::optional<floofy::SlaveConfig> connectedSlave(int id) const;
    double roundTripMs(int id) const;
    void sendInput(const floofy::OutEvent &event);
    void setRemoteFocus(int id, bool focused); // that slave's screen got or lost the keyboard focus

    QVariantList monitors() const;
    QRect layoutBounds() const;
    QRectF layoutBoundsF() const { return layoutBounds(); }
    int activeSlave() const { return m_activeSlave; }
    // Drops a slave's screen at this layout position; it snaps against the nearest edge.
    Q_INVOKABLE void moveSlave(int id, int x, int y);
    QString sharedSlaveName() const;
    QString monitorShortcut() const;
    // Takes a key press (Qt::Key and modifiers) as the new shortcut; false when it cannot be one.
    Q_INVOKABLE bool recordMonitorShortcut(int key, int modifiers);

    int listenPort() const { return m_listenPort; }
    void setListenPort(int port);
    QString slaveKey() const { return m_slaveKey; }
    void setSlaveKey(const QString &key);
    QStringList localAddresses() const { return m_localAddresses; }
    QString slaveStatus() const { return m_slaveStatus; }
    QString slaveStatusTone() const { return m_slaveStatusTone; }

    bool serviceOn() const { return m_serviceOn; }
    bool serviceOutdated() const { return m_serviceOutdated; }
    bool serviceBusy() const { return m_serviceTask != ServiceTask::None; }
    bool displayInstalled() const { return m_displayInstalled; }
    // Each of these makes Windows ask for an administrator's approval.
    Q_INVOKABLE void turnOnService(int port, const QString &key); // also to change the port or key
    Q_INVOKABLE void updateService();
    Q_INVOKABLE void turnOffService();
    Q_INVOKABLE void turnOnDisplay();
    Q_INVOKABLE void turnOffDisplay();

    // Emits summaryChanged() with the current state.
    void updateSummary();
    // Emits remoteDesktopsChanged() with the slaves whose screen can be opened now.
    void updateRemoteDesktops();

    static AppController *instance();

signals:
    void roleChanged();
    void receiveFolderChanged();
    void sidebarCollapsedChanged();
    void fileTargetsChanged();
    void pendingFilesChanged();
    // Something worth a toast; tone is a BToastHost tone.
    void notify(const QString &text, const QString &tone);
    void sharingChanged();
    void testingChanged();
    void testFinished(bool ok, const QString &message);
    void layoutChanged();
    void activeSlaveChanged();
    void monitorShortcutChanged();
    // The monitor ignored a switch. For the tray, as the window is usually closed then.
    void monitorSwitchFailed(const QString &text);
    void slaveSettingsChanged();
    void localAddressesChanged();
    void slaveStatusChanged();
    void serviceChanged();
    // For the tray icon: 0 idle, 1 connected, 2 controlling a slave or viewed by the master; detail
    // for the tooltip.
    void summaryChanged(int state, const QString &detail);
    void slaveConnectedChanged(int id, bool connected);
    void remoteDesktopRequested(int id); // show its screen
    void settingsRequested();            // show the settings
    void updatesChanged();
    void updateAnnounced(const QString &text); // found without a click
    void startsWithWindowsChanged();
    void permissionsChanged();
    void remoteDesktopsChanged(const QList<QPair<int, QString>> &slaves); // id and name

private:
    void applyRole();
    void stopRole();
    QString peerName(int peerId) const;
    void onSyncPairs(int peerId, const QList<floofy::SyncPair> &pairs);
    void applySync();
    void refreshSyncPeers();
    void refreshScreens();
    void normalizeLayout();
    void applyLayout();
    void applyShortcut();
    void toggleMonitor();
    void onMonitorSwitched(int slaveId, int ownInput, bool ok);
    void returnMonitor();
    void setShownSlave(int slaveId);
    void applyMaster();
    void applySlave();
    void onServiceTaskFinished(bool ok, const QString &error);
    void setSlaveState(bool listening, const QString &error, const QString &master);
    void updateSlaveStatus();
    void refreshLocalAddresses();
    floofy::SecretKey keyFor(const QString &passphrase);
    void setViewed(bool viewed);
    void refreshPermissions();

    const QString m_profile;
    QSettings m_settings;
    floofy::Updater *m_updater;
    InstallerRun m_installer;
    Role m_role = Unset;
    QString m_receiveFolder;
    bool m_sidebarCollapsed = false;
    bool m_inputAllowed = false;
    bool m_screenAllowed = false;
    QTimer m_permissionTimer; // while something is not allowed: nobody tells when it is

    QThread m_netThread;
    QThread m_bulkThread;
    floofy::BulkHub *m_bulk = nullptr; // clipboard and files, on the bulk thread
    floofy::BulkListener *m_bulkListener = nullptr; // slave: takes the master's bulk connection, on the bulk thread
    ClipboardSync m_clipboard;
    TransferModel m_transfers;
    QSet<int> m_fileTargets; // peers whose bulk connection is up
    QStringList m_pendingFiles;
    int m_nextTransferId = 1;
    SyncListModel m_syncPairs;
    QHash<QString, FolderWatcher *> m_watchers; // by pair id: the source folders that sync by themselves
    floofy::OutQueue m_queue;
    floofy::MasterHub *m_hub = nullptr;      // while this PC is the master
    floofy::SlaveSession *m_slave = nullptr; // while this PC is a slave without the service
    QHash<QString, floofy::SecretKey> m_keys;
    InputCapture *m_capture = nullptr;   // master: the keyboard and mouse hooks
    InputInjector *m_injector = nullptr; // slave: replays the master's input
    ScreenShare *m_share = nullptr;      // slave: shows the master this screen
    bool m_viewed = false;               // slave: the master is looking at it

    QList<QRect> m_monitors;
    int m_activeSlave = 0;
    int m_remoteFocus = 0; // the slave whose screen has the keyboard focus

    // The monitor shared with a slave. Talking to it is slow, so that happens in the pool, one
    // request at a time.
    QThreadPool m_monitorPool;
    bool m_switchingMonitor = false;
    int m_shownSlave = 0;      // the slave it shows; 0: this PC
    int m_ownMonitorInput = 0; // this PC's input, as last read before switching away; 0: not known yet
    QString m_monitorShortcut; // as Shortcut::parse() reads it
    QTimer m_screenTimer;      // runs until this PC's display has settled after switching back

    SlaveListModel m_slaves;
    bool m_sharing = true;
    bool m_testing = false;
    int m_testRequest = 0;
    QString m_testAddress;
    int m_testPort = 0;

    int m_listenPort = floofy::kDefaultPort;
    QString m_slaveKey;
    QStringList m_localAddresses;
    QTimer m_addressTimer;
    bool m_listening = false;
    QString m_listenError;
    QString m_bulkListenError;
    QString m_masterAddress;
    QString m_slaveStatus;
    QString m_slaveStatusTone = "neutral";

    enum class ServiceTask { None, TurnOn, Update, TurnOff, TurnOnDisplay, TurnOffDisplay };
    ServiceControl m_service;
    bool m_serviceOn = false;
    bool m_serviceOutdated = false;
    bool m_displayInstalled = false;
    bool m_serviceReachable = false;
    ServiceTask m_serviceTask = ServiceTask::None; // waiting for the user's approval, or running
    int m_newPort = 0;  // what TurnOn is about to set
    QString m_newKey;
};
