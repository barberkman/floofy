#pragma once

#include "net/Types.h"

#include <QObject>

#include <condition_variable>
#include <mutex>
#include <thread>

// Captures and encodes this PC's screen on a thread of its own, one frame per request. The
// signals come from that thread.
class ScreenStreamer : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~ScreenStreamer() override;

    void start();
    void stop();
    // One more frame, as soon as the screen changes. keyFrame: at once, and not based on earlier ones.
    void request(bool keyFrame);

signals:
    void frame(const floofy::VideoFrame &frame);
    void stateChanged(const floofy::ScreenState &state);
    void cursorChanged(const floofy::CursorShape &cursor);

private:
    void run();
    bool waitForRequest(); // false: stop
    void pause(int ms);

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    int m_requests = 0;
    bool m_keyFrame = false;
};
