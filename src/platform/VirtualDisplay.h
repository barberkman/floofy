#pragma once

#include "net/Types.h"

#include <QObject>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

// A display without a monitor, in the size the master wants, that is this PC's main display while
// it is shown. On Windows, Floofy's own driver makes it, see windows/driver/README.md; macOS can do it
// by itself. The system takes everything back once the display is gone, which it is at the latest when
// this process ends.
//
// Changing displays takes up to a few seconds, so it happens on a thread of its own. On Windows, that
// thread also gives the sign of life the driver waits for. On a Mac, it waits while the lock screen is
// up, and makes the change after that.
class VirtualDisplay : public QObject
{
    Q_OBJECT

public:
    explicit VirtualDisplay(QObject *parent = nullptr);
    ~VirtualDisplay() override; // hides it

    static bool isInstalled();

    // For ViewMode::FitAlone and FitBeside. Again with other values: changes it.
    void show(const floofy::ViewRequest &view);
    // Unless show() is called again in the meantime.
    void hide(int afterMs);

signals:
    // A floofy::DisplayStatus, from that thread. Also after a show() or hide() that changed nothing.
    void statusChanged(quint8 status);

private:
    using Clock = std::chrono::steady_clock;

    void run();

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    bool m_changed = false; // since the thread last looked
    std::optional<floofy::ViewRequest> m_wanted;
    std::optional<Clock::time_point> m_hideAt;
};
