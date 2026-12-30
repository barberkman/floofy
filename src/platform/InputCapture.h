#pragma once

#include "InputHooks.h"
#include "core/SwitchLogic.h"

#include <QObject>

#include <functional>
#include <mutex>

// The master's eyes: low-level keyboard and mouse hooks on a thread of their own. Every event
// goes through SwitchLogic, which says whether it stays on this PC or goes to a slave; events
// for slaves land in the queue. The hooks are installed only while a slave is connected.
//
// The hook thread does nothing but this. The system stalls all input while a hook runs and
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

    // The picture of this slave's screen has the keyboard focus; 0: none has.
    void setRemote(int slaveId);

signals:
    // The shortcut that switches the shared monitor was pressed. Emitted from the hook thread.
    void monitorShortcut();
    // Which PC has the keyboard and mouse now; 0 is this one. Emitted from the hook thread.
    void activeChanged(int slaveId);

private:
    friend class InputHooks;

    // Gives the logic an event or some news, and carries out what it decides. function: takes the
    // SwitchLogic and returns its Decision. True: keep the event from this PC's own applications.
    template <class Function> bool handle(Function function)
    {
        floofy::Decision decision;
        int before = 0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            before = m_logic.active();
            decision = function(m_logic);
        }
        finish(decision, before);
        return decision.swallow;
    }
    // The hooks may have missed something: forget what is held down.
    void resetInput();
    // Carries out what the logic decided; `before` is who had control before the event.
    void finish(const floofy::Decision &decision, int before);

    floofy::OutQueue *m_queue;
    std::function<void()> m_wake;
    std::mutex m_mutex; // guards m_logic and m_connected
    floofy::SwitchLogic m_logic;
    QSet<int> m_connected;
    InputHooks m_hooks; // the last member: its thread uses the others
};
