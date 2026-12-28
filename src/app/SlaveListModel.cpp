#include "SlaveListModel.h"

using floofy::ConnectError;
using floofy::SlaveStatus;

namespace {

QString errorText(ConnectError error)
{
    switch (error) {
    case ConnectError::None: return QString();
    case ConnectError::NoAnswer: return SlaveListModel::tr("No answer");
    case ConnectError::Refused: return SlaveListModel::tr("Not listening");
    case ConnectError::KeyMismatch: return SlaveListModel::tr("Wrong key");
    case ConnectError::SlaveOlder:
    case ConnectError::SlaveNewer: return SlaveListModel::tr("Different version");
    case ConnectError::Lost: return SlaveListModel::tr("Connection lost");
    }
    return QString();
}

QString statusText(const SlaveStatus &status)
{
    switch (status.state) {
    case SlaveStatus::Off:
        return SlaveListModel::tr("Off");
    case SlaveStatus::Connecting:
        return status.error == ConnectError::None ? SlaveListModel::tr("Connecting") : errorText(status.error);
    case SlaveStatus::Connected:
        return status.udpOk ? SlaveListModel::tr("Connected") : SlaveListModel::tr("Mouse blocked");
    }
    return QString();
}

QString statusTone(const SlaveStatus &status)
{
    switch (status.state) {
    case SlaveStatus::Off:
        return "neutral";
    case SlaveStatus::Connecting:
        return status.error == ConnectError::None ? "neutral" : "danger";
    case SlaveStatus::Connected:
        return status.udpOk ? "success" : "warning";
    }
    return "neutral";
}

QString detailText(const SlaveStatus &status)
{
    if (status.state == SlaveStatus::Connecting)
        return SlaveListModel::versionAdvice(status.error);
    if (status.state != SlaveStatus::Connected)
        return QString();
    if (!status.udpOk)
        return SlaveListModel::tr("Keys and clicks work, but UDP to this slave is blocked, so the cursor cannot move.");
    return SlaveListModel::tr("Round trip %1 ms (worst %2) \u00b7 mouse delay up to %3 ms \u00b7 %4 lost")
        .arg(status.rttMs, 0, 'f', 1)
        .arg(status.worstRttMs, 0, 'f', 1)
        .arg(status.worstMouseDelayMs, 0, 'f', 1)
        .arg(status.lostPackets);
}

} // namespace

// A copied folder is not enough in two cases that are easy to miss: the service runs a copy of its
// own, and starting Floofy while the old one is in the tray only brings up that one.
QString SlaveListModel::versionAdvice(ConnectError error)
{
    if (error == ConnectError::SlaveOlder)
        return tr("An older Floofy runs on that PC. Update it there, quit it from the tray and start it again. "
                  "If its settings then show an Update button for the service, click that too.");
    if (error == ConnectError::SlaveNewer)
        return tr("This PC runs an older Floofy than that one. Update it here, quit it from the tray and start it again.");
    return QString();
}

int SlaveListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant SlaveListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size())
        return QVariant();
    const SlaveEntry &entry = m_entries[index.row()];
    switch (role) {
    case SlaveIdRole: return entry.id;
    case NameRole: return entry.name;
    case AddressRole: return QString("%1:%2").arg(entry.address).arg(entry.port);
    case ConnectedRole: return entry.status.state == SlaveStatus::Connected;
    case StatusTextRole: return statusText(entry.status);
    case StatusToneRole: return statusTone(entry.status);
    case DetailRole: return detailText(entry.status);
    case ScreenXRole: return entry.position.x();
    case ScreenYRole: return entry.position.y();
    case ScreenWidthRole: return entry.screen.width();
    case ScreenHeightRole: return entry.screen.height();
    case BesideRole: return entry.connection == Connection::Beside;
    case RemoteDesktopRole: return entry.connection == Connection::RemoteDesktop;
    case ViewModeRole: return entry.viewMode;
    }
    return QVariant();
}

QHash<int, QByteArray> SlaveListModel::roleNames() const
{
    return {
        { SlaveIdRole, "slaveId" },
        { NameRole, "name" },
        { AddressRole, "address" },
        { ConnectedRole, "connected" },
        { StatusTextRole, "statusText" },
        { StatusToneRole, "statusTone" },
        { DetailRole, "detail" },
        { ScreenXRole, "screenX" },
        { ScreenYRole, "screenY" },
        { ScreenWidthRole, "screenWidth" },
        { ScreenHeightRole, "screenHeight" },
        { BesideRole, "beside" },
        { RemoteDesktopRole, "remoteDesktop" },
        { ViewModeRole, "viewMode" },
    };
}

int SlaveListModel::connectedCount() const
{
    int count = 0;
    for (const SlaveEntry &entry : m_entries)
        count += entry.status.state == SlaveStatus::Connected;
    return count;
}

const SlaveEntry *SlaveListModel::find(int id) const
{
    const int row = rowOf(id);
    return row >= 0 ? &m_entries[row] : nullptr;
}

const SlaveEntry *SlaveListModel::sharingMonitor() const
{
    for (const SlaveEntry &entry : m_entries) {
        if (entry.connection == Connection::MonitorSwitch)
            return &entry;
    }
    return nullptr;
}

int SlaveListModel::rowOf(int id) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id)
            return i;
    }
    return -1;
}

void SlaveListModel::load(QSettings &settings)
{
    beginResetModel();
    m_entries.clear();
    const int size = settings.beginReadArray("slaves");
    for (int i = 0; i < size; ++i) {
        settings.setArrayIndex(i);
        SlaveEntry entry;
        entry.id = settings.value("id").toInt();
        entry.name = settings.value("name").toString();
        entry.address = settings.value("address").toString();
        entry.port = quint16(settings.value("port", floofy::kDefaultPort).toUInt());
        entry.key = settings.value("key").toString();
        entry.position = settings.value("position").toPoint();
        entry.screen = settings.value("screen", entry.screen).toSize();
        // Older versions only knew whether the monitor was shared.
        const Connection old = settings.value("sharesMonitor").toBool() ? Connection::MonitorSwitch : Connection::Beside;
        entry.connection = Connection(settings.value("connection", int(old)).toInt());
        entry.monitorInput = settings.value("monitorInput", entry.monitorInput).toInt();
        entry.viewMode = qBound(0, settings.value("viewMode", entry.viewMode).toInt(), int(floofy::ViewMode::OwnScreen));
        m_entries.append(entry);
        m_nextId = qMax(m_nextId, entry.id + 1);
    }
    settings.endArray();
    endResetModel();
    emit countChanged();
}

void SlaveListModel::save(QSettings &settings) const
{
    settings.remove("slaves");
    settings.beginWriteArray("slaves", int(m_entries.size()));
    for (int i = 0; i < m_entries.size(); ++i) {
        const SlaveEntry &entry = m_entries[i];
        settings.setArrayIndex(i);
        settings.setValue("id", entry.id);
        settings.setValue("name", entry.name);
        settings.setValue("address", entry.address);
        settings.setValue("port", entry.port);
        settings.setValue("key", entry.key);
        settings.setValue("position", entry.position);
        settings.setValue("screen", entry.screen);
        settings.setValue("connection", int(entry.connection));
        settings.setValue("monitorInput", entry.monitorInput);
        settings.setValue("viewMode", entry.viewMode);
    }
    settings.endArray();
}

int SlaveListModel::add(SlaveEntry entry)
{
    entry.id = m_nextId++;
    beginInsertRows(QModelIndex(), int(m_entries.size()), int(m_entries.size()));
    m_entries.append(entry);
    endInsertRows();
    emit countChanged();
    return entry.id;
}

void SlaveListModel::update(const SlaveEntry &entry)
{
    const int row = rowOf(entry.id);
    if (row < 0)
        return;
    m_entries[row] = entry;
    emit dataChanged(index(row), index(row));
}

void SlaveListModel::remove(int id)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    const bool wasConnected = m_entries[row].status.state == SlaveStatus::Connected;
    beginRemoveRows(QModelIndex(), row, row);
    m_entries.removeAt(row);
    endRemoveRows();
    emit countChanged();
    if (wasConnected)
        emit connectedCountChanged();
}

void SlaveListModel::setStatus(int id, const SlaveStatus &status)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    const bool connectionChanged =
        (m_entries[row].status.state == SlaveStatus::Connected) != (status.state == SlaveStatus::Connected);
    m_entries[row].status = status;
    emit dataChanged(index(row), index(row),
                     { ConnectedRole, StatusTextRole, StatusToneRole, DetailRole });
    if (connectionChanged)
        emit connectedCountChanged();
}
