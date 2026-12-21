#include "SwitchLogic.h"

#include <array>

namespace floofy {

namespace {

QPoint clampTo(const QPoint &point, const QRect &rect)
{
    return QPoint(qBound(rect.left(), point.x(), rect.right()), qBound(rect.top(), point.y(), rect.bottom()));
}

// A diagonal move out of `from` can miss the neighbouring screen by a few pixels on the other
// axis. So besides the target itself, try it with one axis kept inside `from`.
std::array<QPoint, 3> candidates(const QPoint &to, const QRect &from)
{
    const QPoint inside = clampTo(to, from);
    return { to, QPoint(to.x(), inside.y()), QPoint(inside.x(), to.y()) };
}

} // namespace

SwitchLogic::SwitchLogic(Sink sink)
    : m_sink(std::move(sink))
{
}

Decision SwitchLogic::setLayout(const Layout &layout)
{
    Decision decision;
    if (m_active != 0 && !layout.slave(m_active))
        decision = returnToMaster();
    m_layout = layout;
    if (m_active != 0)
        m_cursor = clampTo(m_cursor, m_layout.slave(m_active)->rect);
    return decision;
}

Decision SwitchLogic::setConnected(int slaveId, bool connected)
{
    if (connected) {
        m_connected.insert(slaveId);
        return {};
    }
    m_connected.remove(slaveId);
    return m_active == slaveId ? returnToMaster() : Decision{};
}

void SwitchLogic::resetInput()
{
    m_buttons = 0;
    m_keyOwners.clear();
}

Decision SwitchLogic::mouseMove(const QPoint &to, const QPoint &cursor)
{
    if (m_active == 0) {
        // The common case first: an ordinary move on the master's own screens.
        if (m_connected.isEmpty() || m_buttons != 0 || m_layout.monitorAt(to) >= 0)
            return {};
        const int monitor = m_layout.monitorAt(cursor);
        if (monitor < 0)
            return {};
        for (const QPoint &point : candidates(to, m_layout.monitors[monitor])) {
            if (const SlaveScreen *slave = connectedSlaveAt(point))
                return enterFromMaster(*slave, point, cursor);
        }
        return {};
    }

    // A slave is active: the master's cursor stays parked, so `to - cursor` is the movement.
    const QRect screen = m_layout.slave(m_active)->rect;
    const QPoint next = m_cursor + (to - cursor);
    if (next == m_cursor)
        return { true };
    if (!screen.contains(next) && m_buttons == 0) {
        for (const QPoint &point : candidates(next, screen)) {
            if (screen.contains(point))
                continue;
            if (m_layout.monitorAt(point) >= 0) {
                leaveSlave();
                return { true, true, point };
            }
            if (const SlaveScreen *other = connectedSlaveAt(point)) {
                leaveSlave();
                enterSlave(*other, point);
                return { true };
            }
        }
    }
    m_cursor = clampTo(next, screen);
    m_sink(mouseEvent(OutEvent::Move));
    return { true };
}

Decision SwitchLogic::mouseButton(quint8 button, bool down)
{
    const quint8 bit = quint8(1u << (button & 7));
    int owner = m_active;
    if (down) {
        m_buttons |= bit;
        m_buttonOwners[button & 7] = m_active;
    } else {
        m_buttons &= ~bit;
        owner = m_buttonOwners[button & 7];
        m_buttonOwners[button & 7] = 0;
    }
    if (owner == 0)
        return {};
    // A release for a slave that control has left is dropped: that slave already let go.
    if (owner == m_active) {
        OutEvent event = mouseEvent(OutEvent::Button);
        event.button = button;
        event.down = down;
        m_sink(event);
    }
    return { true };
}

Decision SwitchLogic::mouseWheel(qint16 delta, bool horizontal)
{
    if (m_active == 0)
        return {};
    OutEvent event = mouseEvent(OutEvent::Wheel);
    event.delta = delta;
    event.horizontal = horizontal;
    m_sink(event);
    return { true };
}

Decision SwitchLogic::key(quint32 vk, quint32 scan, bool extended, bool down)
{
    const quint32 id = scan ? (scan << 1 | quint32(extended)) : (0x10000u | vk);

    // A key belongs to the PC that got its press, until it is released.
    int owner = m_active;
    const auto it = m_keyOwners.find(id);
    if (it != m_keyOwners.end()) {
        owner = it.value();
        if (!down)
            m_keyOwners.erase(it);
    } else if (down) {
        m_keyOwners.insert(id, m_active);
    }
    if (owner == 0)
        return {};
    // AltGr arrives as a real right Alt plus a made-up left Ctrl with scancode 0x21D. The
    // slave's keyboard layout makes up that Ctrl again from the Alt, so it is not sent.
    if (owner == m_active && scan != 0x21D) {
        OutEvent event;
        event.type = OutEvent::Key;
        event.target = owner;
        event.scan = quint16(scan);
        event.vk = quint16(vk);
        event.extended = extended;
        event.down = down;
        m_sink(event);
    }
    return { true };
}

Decision SwitchLogic::returnToMaster()
{
    if (m_active == 0)
        return {};
    leaveSlave();
    return { false, true, m_returnPoint };
}

const SlaveScreen *SwitchLogic::connectedSlaveAt(const QPoint &point) const
{
    const SlaveScreen *slave = m_layout.slaveAt(point);
    return slave && m_connected.contains(slave->id) ? slave : nullptr;
}

// Control leaves the master: remember where its cursor was and park it in the bottom-right
// corner of its monitor, where the arrow is off-screen.
Decision SwitchLogic::enterFromMaster(const SlaveScreen &slave, const QPoint &at, const QPoint &cursor)
{
    m_returnPoint = cursor;
    const int monitor = m_layout.monitorAt(cursor);
    const QRect park = m_layout.monitors.value(monitor >= 0 ? monitor : 0);
    enterSlave(slave, at);
    return { true, true, park.bottomRight() };
}

void SwitchLogic::enterSlave(const SlaveScreen &slave, const QPoint &at)
{
    m_active = slave.id;
    m_cursor = clampTo(at, slave.rect);
    m_sink(mouseEvent(OutEvent::Enter));
}

void SwitchLogic::leaveSlave()
{
    m_sink(mouseEvent(OutEvent::Leave));
    m_active = 0;
}

// An event for the active slave, carrying the cursor position on that slave's screen.
OutEvent SwitchLogic::mouseEvent(OutEvent::Type type) const
{
    const QPoint position = m_cursor - m_layout.slave(m_active)->rect.topLeft();
    OutEvent event;
    event.type = type;
    event.target = m_active;
    event.x = position.x();
    event.y = position.y();
    return event;
}

} // namespace floofy
