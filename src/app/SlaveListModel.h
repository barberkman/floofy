#pragma once

#include "net/Types.h"

#include <QAbstractListModel>
#include <QPoint>
#include <QSettings>
#include <QtQml/qqmlregistration.h>

// How the user works with a slave; also the order of the choices in SlaveDialog.qml.
enum class Connection {
    Beside,        // it has a screen of its own next to this PC's; the cursor crosses over
    MonitorSwitch, // it is another input of this PC's main display; a shortcut switches
    RemoteDesktop, // its screen is shown in the main window here
};

// A slave as the master knows it: what the user typed, where it sits in the layout, and how
// its connection is doing.
struct SlaveEntry
{
    int id = 0;
    QString name;
    QString address;
    quint16 port = floofy::kDefaultPort;
    QString key; // the passphrase as typed
    QPoint position;            // top-left of its screen in the layout
    QSize screen{ 1920, 1080 }; // its screen size as last reported
    Connection connection = Connection::Beside; // only Beside has a place in the layout
    int monitorInput = 17; // MonitorSwitch: which input it is, as the MCCS code: HDMI 1
    int viewMode = floofy::ViewMode::FitAlone; // RemoteDesktop: how it is shown at first
    floofy::SlaveStatus status;
};

// The master's list of slaves, for the Settings page.
class SlaveListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by App.slaves")
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int connectedCount READ connectedCount NOTIFY connectedCountChanged)

public:
    enum Roles {
        SlaveIdRole = Qt::UserRole + 1,
        NameRole,
        AddressRole,    // "192.168.1.20:47600"
        ConnectedRole,
        StatusTextRole, // "Connected", "Wrong key", ...
        StatusToneRole, // a DsBadge tone
        DetailRole,     // latency figures while connected
        ScreenXRole,    // where its screen sits in the layout
        ScreenYRole,
        ScreenWidthRole,
        ScreenHeightRole,
        BesideRole,        // its connection is Connection::Beside, and so on
        RemoteDesktopRole,
        ViewModeRole, // a RemoteScreen.Mode
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // What to do about two versions that cannot talk to each other; empty for other errors.
    static QString versionAdvice(floofy::ConnectError error);

    int count() const { return int(m_entries.size()); }
    int connectedCount() const;
    const QList<SlaveEntry> &entries() const { return m_entries; }
    const SlaveEntry *find(int id) const;
    const SlaveEntry *sharingMonitor() const; // at most one slave does

    void load(QSettings &settings);
    void save(QSettings &settings) const;

    int add(SlaveEntry entry); // assigns and returns the id
    void update(const SlaveEntry &entry);
    void remove(int id);
    void setStatus(int id, const floofy::SlaveStatus &status);

signals:
    void countChanged();
    void connectedCountChanged();

private:
    int rowOf(int id) const;

    QList<SlaveEntry> m_entries;
    int m_nextId = 1;
};
