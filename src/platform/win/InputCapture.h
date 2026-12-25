#pragma once

#include "core/SwitchLogic.h"

#include <QObject>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

// The master's eyes: low-level keyboard and mouse hooks on a thread of their own. Every event
// goes through SwitchLogic, which says whether it stays on this PC or goes to a slave; events
// for slaves land in the queue. The hooks are installed only while a slave is connected.
//
// The hook thread does nothing but this. Windows stalls all input while a hook runs and
// silently removes hooks that answer slowly, so it never waits on the network or the GUI.
class InputCapture : public QObject
{
    Q_OBJECT

public:
    // wake is called (on the hook thread) when the queue goes from empty to non-empty.
    InputCapture(floofy::OutQueue *queue, std::function<void()> wake, QObject *parent = nullptr);
    ~InputCapture() override;

    // All thread-safe.
    void setLayout(const floofy::Layout &layout);
    void setConnected(int slaveId, bool connected);
    void setShortcut(const floofy::Shortcut &shortcut);
    // The shared monitor now shows this slave, or this PC (0): control goes there.
    void showSlave(int slaveId);

    // The window that shows this slave's screen has the keyboard focus; 0: none has.
    void setRemote(int slaveId);

signals:
    // The shortcut that switches the shared monitor was pressed. Emitted from the hook thread.
    void monitorShortcut();
    // Which PC has the keyboard and mouse now; 0 is this one. Emitted from the hook thread.
    void activeChanged(int slaveId);

private:
    struct Platform; // keeps windows.h out of this header
    friend struct Platform;

    void run();
    // Carries out what the logic decided; `before` is who had control before the event.
    void finish(const floofy::Decision &decision, int before);

    floofy::OutQueue *m_queue;
    std::function<void()> m_wake;
    std::mutex m_mutex; // guards m_logic and m_connected
    floofy::SwitchLogic m_logic;
    QSet<int> m_connected;
    std::atomic<bool> m_warping{ false }; // our own SetCursorPos is in progress
    std::thread m_thread;
    unsigned long m_threadId = 0;
};
