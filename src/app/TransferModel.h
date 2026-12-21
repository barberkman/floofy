#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

// File transfers for the Files page, newest first: the ones being sent and the ones arriving.
class TransferModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by App.transfers")
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool hasFinished READ hasFinished NOTIFY hasFinishedChanged)

public:
    enum Roles {
        TransferIdRole = Qt::UserRole + 1,
        NameRole,
        ActiveRole,     // still waiting or running: can be cancelled
        ProgressRole,   // 0..1
        StatusTextRole, // "To Laptop · 12 MB of 40 MB", "From Laptop · 40 MB · saved", ...
        FailedRole,
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_transfers.size()); }
    bool hasFinished() const;

    void add(int id, const QString &name, bool incoming, const QString &peer, qint64 size);
    void setProgress(int id, qint64 done, qint64 total);
    void finish(int id, bool ok, const QString &message);
    QString name(int id) const;
    bool isIncoming(int id) const;

    Q_INVOKABLE void clearFinished();

signals:
    void countChanged();
    void hasFinishedChanged();

private:
    enum State { Running, Done, Failed };

    struct Transfer
    {
        int id = 0;
        QString name;
        bool incoming = false;
        QString peer;
        qint64 size = 0;
        qint64 done = 0;
        State state = Running;
        QString message;
    };

    int rowOf(int id) const;

    QList<Transfer> m_transfers;
};
