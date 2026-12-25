#pragma once

#include "Link.h"

#include <QTimer>

class QTcpSocket;

namespace floofy {

// The master's end of the video connection to one slave: connects, keeps reconnecting, and asks
// for frames. Lives on the thread that decodes them.
class ViewClient : public QObject
{
    Q_OBJECT

public:
    explicit ViewClient(QObject *parent = nullptr);
    ~ViewClient() override;

    void connectTo(const QString &address, quint16 port, const SecretKey &key); // keeps reconnecting
    void stop();
    // While paused no more frames are asked for, so the slave stops making them.
    void setPaused(bool paused);

    // The frame from frame() has been dealt with: ask for another. keyFrame: the ones after it can
    // not be decoded any more, start afresh.
    void next(bool keyFrame);

signals:
    // Also emitted when a connection is lost; frames then start afresh with a key frame.
    void connectedChanged(bool connected);
    void frame(const floofy::VideoFrame &frame);
    void stateChanged(const floofy::ScreenState &state);
    void cursorChanged(const floofy::CursorShape &cursor);

private:
    void connectNow();
    void linkLost();
    void onMessage(const Message &message);
    void request();

    QString m_address;
    quint16 m_port = 0;
    SecretKey m_key{};
    bool m_active = false; // between connectTo() and stop()

    QTcpSocket *m_socket = nullptr; // while connecting
    Link *m_link = nullptr;
    bool m_connected = false; // hello exchanged
    QTimer m_attemptTimer;    // connecting and saying hello must finish in time
    QTimer m_retryTimer;

    bool m_paused = false;
    int m_owed = 0; // requests to send as soon as it is not paused
    bool m_keyFrame = false;
};

} // namespace floofy
