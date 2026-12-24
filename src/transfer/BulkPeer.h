#pragma once

#include "net/Link.h"

#include <QFile>
#include <QHash>
#include <QList>
#include <QObject>
#include <QTimer>

#include <memory>

class QTcpSocket;

namespace floofy {

class FolderSync;

// One PC on the bulk channel: the clipboard and files exchanged with it. The master opens
// this connection to each slave (connectTo); a slave is handed the master's (adopt). Lives on
// the bulk thread, where slow disk and image work cannot delay input.
//
// Transfer ids: positive ones are chosen by the caller for files it sends; negative ones are
// made up here for files that arrive. The files of a folder sync pass travel the same way but
// report to sync() instead of the signals below.
class BulkPeer : public QObject
{
    Q_OBJECT

public:
    explicit BulkPeer(int id, QObject *parent = nullptr);
    ~BulkPeer() override;

    bool isReady() const { return m_ready; }
    FolderSync *sync() const { return m_sync; }

    void connectTo(const QString &address, quint16 port, const SecretKey &key); // keeps reconnecting
    void adopt(Link *link);
    void setReceiveFolder(const QString &folder) { m_receiveFolder = folder; }

    void sendClipboard(quint8 kind, const QByteArray &data);
    void sendFile(int transferId, const QString &path);
    // True when the transfer belonged to this peer.
    bool cancel(int transferId);

signals:
    void readyChanged(int peerId, bool ready);
    void clipboardReceived(int peerId, quint8 kind, const QByteArray &data);
    void incomingStarted(int transferId, int peerId, const QString &name, qint64 size);
    void progress(int transferId, qint64 done, qint64 total);
    // message: where a received file was saved, or why the transfer failed.
    void finished(int transferId, bool ok, const QString &message);

private:
    struct Outgoing
    {
        int id = 0;
        QString path;
        QString pair; // set for a file of a sync pass, along with ...
        QString name; // ... its path relative to the pair's folder
    };
    struct Incoming
    {
        int localId = 0;
        std::shared_ptr<QFile> file;
        QString finalPath;
        qint64 size = 0;
        qint64 received = 0;
        quint64 reportedAt = 0;
        QString pair;     // set for a file of a sync pass, along with ...
        qint64 mtime = 0; // ... the modified time it gets
    };

    void connectNow();
    void setLink(Link *link);
    void onLinkReady();
    void onMessage(const Message &message);
    void linkLost();
    void pump();
    void finish(int transferId, bool ok, const QString &message);
    void dropSyncFiles(const QString &pairId);
    void beginIncoming(const FileBegin &begin);
    void failIncoming(quint32 wireId, const QString &reason, bool tellSender);

    const int m_id;
    FolderSync *m_sync;
    bool m_client = false;
    QString m_address;
    quint16 m_port = 0;
    SecretKey m_key{};
    QString m_receiveFolder;

    QTcpSocket *m_socket = nullptr; // while connecting
    Link *m_link = nullptr;
    bool m_ready = false; // hello exchanged
    QTimer m_attemptTimer; // connecting and saying hello must finish in time
    QTimer m_retryTimer;

    // Sending: one file at a time, the rest wait.
    QList<Outgoing> m_queue;
    std::unique_ptr<QFile> m_sending;
    int m_sendingId = 0;
    QString m_sendingPair; // set for a file of a sync pass
    qint64 m_sent = 0;
    quint64 m_sendReportedAt = 0;
    bool m_pumping = false;
    QHash<int, qint64> m_awaitingResult; // fully sent, waiting for the receiver's verdict

    QHash<quint32, Incoming> m_incoming; // by the sender's id
};

} // namespace floofy
