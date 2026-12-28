#pragma once

#include <QObject>
#include <QThread>

namespace floofy {
class SlaveSession;
class ViewServer;
}
class ScreenStreamer;
class VirtualDisplay;

// Lets the master of a SlaveSession see this PC's screen: takes the video connections it accepts
// and streams to them, away from the threads that handle input and files. Nothing is captured
// while nobody is looking. The master may have the desktop take its page's size meanwhile, on a
// virtual display.
class ScreenShare : public QObject
{
    Q_OBJECT

public:
    // The session must not be listening yet.
    explicit ScreenShare(floofy::SlaveSession *session, QObject *parent = nullptr);
    ~ScreenShare() override;

signals:
    void viewingChanged(bool viewing);

private:
    QThread m_thread;
    floofy::ViewServer *m_server; // all live on the thread
    ScreenStreamer *m_streamer;
    VirtualDisplay *m_display;
};
