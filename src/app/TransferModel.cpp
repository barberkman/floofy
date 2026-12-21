#include "TransferModel.h"

#include <QLocale>

int TransferModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_transfers.size());
}

QVariant TransferModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_transfers.size())
        return QVariant();
    const Transfer &t = m_transfers[index.row()];
    switch (role) {
    case TransferIdRole: return t.id;
    case NameRole: return t.name;
    case ActiveRole: return t.state == Running;
    case ProgressRole: return t.size > 0 ? double(t.done) / double(t.size) : (t.state == Done ? 1.0 : 0.0);
    case FailedRole: return t.state == Failed;
    case StatusTextRole: {
        const QLocale locale;
        const QString direction = t.incoming ? tr("From %1").arg(t.peer) : tr("To %1").arg(t.peer);
        const QString size = locale.formattedDataSize(t.size);
        switch (t.state) {
        case Running:
            return tr("%1 \u00b7 %2 of %3").arg(direction, locale.formattedDataSize(t.done), size);
        case Done:
            return tr("%1 \u00b7 %2 \u00b7 %3").arg(direction, size, t.incoming ? tr("saved") : tr("sent"));
        case Failed:
            return tr("%1 \u00b7 %2").arg(direction, t.message);
        }
        return QString();
    }
    }
    return QVariant();
}

QHash<int, QByteArray> TransferModel::roleNames() const
{
    return {
        { TransferIdRole, "transferId" },
        { NameRole, "name" },
        { ActiveRole, "active" },
        { ProgressRole, "progress" },
        { StatusTextRole, "statusText" },
        { FailedRole, "failed" },
    };
}

bool TransferModel::hasFinished() const
{
    for (const Transfer &t : m_transfers) {
        if (t.state != Running)
            return true;
    }
    return false;
}

int TransferModel::rowOf(int id) const
{
    for (int i = 0; i < m_transfers.size(); ++i) {
        if (m_transfers[i].id == id)
            return i;
    }
    return -1;
}

void TransferModel::add(int id, const QString &name, bool incoming, const QString &peer, qint64 size)
{
    Transfer t;
    t.id = id;
    t.name = name;
    t.incoming = incoming;
    t.peer = peer;
    t.size = size;
    beginInsertRows(QModelIndex(), 0, 0);
    m_transfers.prepend(t);
    endInsertRows();
    emit countChanged();
}

void TransferModel::setProgress(int id, qint64 done, qint64 total)
{
    const int row = rowOf(id);
    if (row < 0 || m_transfers[row].state != Running)
        return;
    m_transfers[row].done = done;
    m_transfers[row].size = total;
    emit dataChanged(index(row), index(row), { ProgressRole, StatusTextRole });
}

void TransferModel::finish(int id, bool ok, const QString &message)
{
    const int row = rowOf(id);
    if (row < 0 || m_transfers[row].state != Running)
        return;
    const bool hadFinished = hasFinished();
    Transfer &t = m_transfers[row];
    t.state = ok ? Done : Failed;
    t.message = message;
    if (ok)
        t.done = t.size;
    emit dataChanged(index(row), index(row));
    if (!hadFinished)
        emit hasFinishedChanged();
}

QString TransferModel::name(int id) const
{
    const int row = rowOf(id);
    return row >= 0 ? m_transfers[row].name : QString();
}

bool TransferModel::isIncoming(int id) const
{
    const int row = rowOf(id);
    return row >= 0 && m_transfers[row].incoming;
}

void TransferModel::clearFinished()
{
    for (int row = int(m_transfers.size()) - 1; row >= 0; --row) {
        if (m_transfers[row].state == Running)
            continue;
        beginRemoveRows(QModelIndex(), row, row);
        m_transfers.removeAt(row);
        endRemoveRows();
    }
    emit countChanged();
    emit hasFinishedChanged();
}
