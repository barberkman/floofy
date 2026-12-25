#include "SwitchLogic.h"

#include <array>

namespace floofy {

namespace {

constexpr int kNobody = -1; // owns the shortcut's key: neither the master nor a slave gets it

// The scancode of the left Ctrl that Windows makes up for AltGr.
constexpr quint32 kAltGrCtrlScan = 0x21D;

// Bits of m_modifiers. The hook always reports the left or right key, never the generic one.
enum Modifier : quint32 {
    LeftShift = 1, RightShift = 2, LeftCtrl = 4, RightCtrl = 8, LeftAlt = 16, RightAlt = 32,
    LeftWin = 64, RightWin = 128, AltGr = 256
};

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
    const SlaveScreen *shown = m_layout.slave(m_shown);
    if (!shown || !shown->shared)
        m_shown = 0;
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
    if (m_shown == slaveId)
        m_shown = 0;
    if (m_remote == slaveId)
        m_remote = 0;
    return m_active == slaveId ? returnToMaster() : Decision{};
}

Decision SwitchLogic::show(int slaveId, const QPoint &cursor)
{
    const SlaveScreen *slave = m_layout.slave(slaveId);
    m_shown = slave && slave->shared && m_connected.contains(slaveId) ? slaveId : 0;
    if (m_active == m_shown)
        return {};
    if (m_shown == 0)
        return returnToMaster();
    if (m_active == 0)
        return enterFromMaster(*slave, slave->rect.center(), cursor);
    leaveSlave();
    enterSlave(*slave, slave->rect.center());
    return {};
}

void SwitchLogic::resetInput()
{
    m_buttons = 0;
    m_keyOwners.clear();
    m_modifiers = 0;
}

Decision SwitchLogic::mouseMove(const QPoint &to, const QPoint &cursor)
{
    if (m_active == 0) {
        if (m_connected.isEmpty() || m_buttons != 0)
            return {};
        // While the shared monitor shows a slave, that area is the slave's.
        if (m_shown != 0 && m_layout.slave(m_shown)->rect.contains(to))
            return enterFromMaster(*m_layout.slave(m_shown), to, cursor);
        // The common case: an ordinary move on the master's own screens.
        if (m_layout.monitorAt(to) >= 0)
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
            // Slaves first: the shared monitor may show one of them.
            if (const SlaveScreen *other = connectedSlaveAt(point)) {
                leaveSlave();
                enterSlave(*other, point);
                return { true };
            }
            if (m_layout.monitorAt(point) >= 0) {
                leaveSlave();
                return { true, true, point };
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
    trackModifier(vk, scan, down);

    // A key belongs to the PC that got its press, until it is released.
    int owner = keyTarget();
    const auto it = m_keyOwners.find(id);
    if (it != m_keyOwners.end()) {
        owner = it.value();
        if (!down)
            m_keyOwners.erase(it);
    } else if (down && isShortcut(vk)) {
        m_keyOwners.insert(id, kNobody);
        return { true, false, QPoint(), true };
    } else if (down) {
        m_keyOwners.insert(id, owner);
    }
    if (owner == 0)
        return {};
    // AltGr arrives as a real right Alt plus a made-up left Ctrl with scancode 0x21D. The
    // slave's keyboard layout makes up that Ctrl again from the Alt, so it is not sent.
    if (owner == keyTarget() && scan != kAltGrCtrlScan) {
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

void SwitchLogic::trackModifier(quint32 vk, quint32 scan, bool down)
{
    quint32 bit = 0;
    switch (vk) {
    case 0xA0: bit = LeftShift; break;
    case 0xA1: bit = RightShift; break;
    case 0xA2: bit = scan == kAltGrCtrlScan ? AltGr : LeftCtrl; break;
    case 0xA3: bit = RightCtrl; break;
    case 0xA4: bit = LeftAlt; break;
    case 0xA5: bit = RightAlt; break;
    case 0x5B: bit = LeftWin; break;
    case 0x5C: bit = RightWin; break;
    }
    if (down)
        m_modifiers |= bit;
    else
        m_modifiers &= ~bit;
}

// The shortcut counts only while there is a slave to switch the shared monitor to. With AltGr
// it never does: that types characters.
bool SwitchLogic::isShortcut(quint32 vk) const
{
    const auto held = [this](quint32 bits) { return (m_modifiers & bits) != 0; };
    if (m_shortcut.vk == 0 || vk != m_shortcut.vk || held(AltGr) || m_shortcut.ctrl != held(LeftCtrl | RightCtrl)
        || m_shortcut.alt != held(LeftAlt | RightAlt) || m_shortcut.shift != held(LeftShift | RightShift)
        || m_shortcut.win != held(LeftWin | RightWin))
        return false;
    for (const SlaveScreen &slave : m_layout.slaves) {
        if (slave.shared && m_connected.contains(slave.id))
            return true;
    }
    return false;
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
    // The shared monitor's area belongs to the slave it shows, and to no other shared slave.
    for (const SlaveScreen &slave : m_layout.slaves) {
        if (slave.rect.contains(point) && m_connected.contains(slave.id) && (!slave.shared || slave.id == m_shown))
            return &slave;
    }
    return nullptr;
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
    const SlaveScreen &slave = *m_layout.slave(m_active);
    QPoint position = m_cursor - slave.rect.topLeft();
    if (slave.shared) {
        position = QPoint(position.x() * slave.size.width() / slave.rect.width(),
                          position.y() * slave.size.height() / slave.rect.height());
    }
    OutEvent event;
    event.type = type;
    event.target = m_active;
    event.x = position.x();
    event.y = position.y();
    return event;
}

} // namespace floofy
