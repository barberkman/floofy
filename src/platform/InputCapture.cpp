#include "InputCapture.h"

using namespace floofy;

InputCapture::InputCapture(OutQueue *queue, std::function<void()> wake, QObject *parent)
    : QObject(parent)
    , m_queue(queue)
    , m_wake(std::move(wake))
    , m_logic([this](const OutEvent &event) {
        if (m_queue->push(event))
            m_wake();
    })
    , m_hooks(this)
{
}

InputCapture::~InputCapture() = default;

void InputCapture::finish(const Decision &decision, int before)
{
    int after = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        after = m_logic.active();
    }
    if (decision.warp)
        m_hooks.warp(decision.warpTo, after != 0);
    if (after != before) {
        m_hooks.setAway(after != 0);
        emit activeChanged(after);
    }
    if (decision.switchMonitor)
        emit monitorShortcut();
}

void InputCapture::resetInput()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logic.resetInput();
}

void InputCapture::setLayout(const Layout &layout)
{
    handle([&](SwitchLogic &logic) { return logic.setLayout(layout); });
}

void InputCapture::setShortcut(const Shortcut &shortcut)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logic.setShortcut(shortcut);
}

void InputCapture::setRemote(int slaveId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logic.setRemote(slaveId);
}

void InputCapture::showSlave(int slaveId)
{
    handle([&](SwitchLogic &logic) { return logic.show(slaveId, InputHooks::cursor()); });
}

void InputCapture::setConnected(int slaveId, bool connected)
{
    handle([&](SwitchLogic &logic) {
        const bool hadAny = !m_connected.isEmpty();
        if (connected)
            m_connected.insert(slaveId);
        else
            m_connected.remove(slaveId);
        const Decision decision = logic.setConnected(slaveId, connected);
        // The hooks cost every mouse move a round trip to this process, so they are only
        // installed while there is a slave to hand input to.
        if (!hadAny && !m_connected.isEmpty()) {
            logic.resetInput();
            m_hooks.install();
        } else if (hadAny && m_connected.isEmpty()) {
            m_hooks.remove();
        }
        return decision;
    });
}
