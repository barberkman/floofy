#pragma once

#include <QtGlobal>

#include <mutex>
#include <vector>

namespace floofy {

// Something the master sends to a slave, as decided by SwitchLogic.
struct OutEvent
{
    enum Type : quint8 { Move, Enter, Leave, Button, Wheel, Key };

    Type type = Move;
    int target = 0;      // slave id
    qint32 x = 0;        // position on the slave's screen, for every mouse event
    qint32 y = 0;
    quint8 button = 0;
    bool down = false;   // Button, Key
    qint16 delta = 0;    // Wheel
    bool horizontal = false;
    quint16 scan = 0;    // Key
    quint16 vk = 0;
    bool extended = false;
};

// Hands events from the hook thread to the network thread. Consecutive moves to the same slave
// merge into one, so a busy network thread sends the newest position instead of a backlog.
class OutQueue
{
public:
    // True when the queue was empty: the consumer needs a wake-up.
    bool push(const OutEvent &event)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const bool wasEmpty = m_events.empty();
        if (!wasEmpty && event.type == OutEvent::Move) {
            OutEvent &last = m_events.back();
            if (last.type == OutEvent::Move && last.target == event.target) {
                last = event;
                return false;
            }
        }
        m_events.push_back(event);
        return wasEmpty;
    }

    std::vector<OutEvent> drain()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::vector<OutEvent> events;
        events.swap(m_events);
        return events;
    }

private:
    std::mutex m_mutex;
    std::vector<OutEvent> m_events;
};

} // namespace floofy
