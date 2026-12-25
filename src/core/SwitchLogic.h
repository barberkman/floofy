#pragma once

#include "Layout.h"
#include "OutQueue.h"
#include "Shortcut.h"

#include <QHash>
#include <QSet>

#include <functional>

namespace floofy {

// What the hook must do with the event it just reported.
struct Decision
{
    bool swallow = false; // keep it from the master's own applications
    bool warp = false;    // move the master's cursor to warpTo
    QPoint warpTo;
    bool switchMonitor = false; // the shortcut that switches the shared monitor was pressed
};

// Decides, for every keyboard and mouse event on the master, whether it belongs to the master
// or to a slave, and when control moves between them. Pure logic: no Windows calls, no I/O.
// Events for slaves go to the sink. Slave id 0 means the master itself.
class SwitchLogic
{
public:
    using Sink = std::function<void(const OutEvent &)>;

    explicit SwitchLogic(Sink sink);

    // These return a warp when the change takes control away from the active slave.
    Decision setLayout(const Layout &layout);
    Decision setConnected(int slaveId, bool connected);
    // The shared monitor now shows this slave, or the master (0). Control goes there too.
    // cursor: where the master's cursor is.
    Decision show(int slaveId, const QPoint &cursor);
    void setShortcut(const Shortcut &shortcut) { m_shortcut = shortcut; }
    // The window that shows this slave's screen has the keyboard focus; 0: none has. The keyboard
    // goes there while no slave has control through the layout. The window handles the mouse.
    void setRemote(int slaveId) { m_remote = m_connected.contains(slaveId) ? slaveId : 0; }
    // Forget held keys and buttons, e.g. when the hooks are installed again.
    void resetInput();

    int active() const { return m_active; }

    // to: where Windows would put the cursor; cursor: where it is now.
    Decision mouseMove(const QPoint &to, const QPoint &cursor);
    Decision mouseButton(quint8 button, bool down);
    Decision mouseWheel(qint16 delta, bool horizontal);
    Decision key(quint32 vk, quint32 scan, bool extended, bool down);

private:
    int keyTarget() const { return m_active != 0 ? m_active : m_remote; }
    Decision returnToMaster();
    const SlaveScreen *connectedSlaveAt(const QPoint &point) const;
    Decision enterFromMaster(const SlaveScreen &slave, const QPoint &at, const QPoint &cursor);
    void enterSlave(const SlaveScreen &slave, const QPoint &at);
    void leaveSlave();
    void trackModifier(quint32 vk, quint32 scan, bool down);
    bool isShortcut(quint32 vk) const;
    OutEvent mouseEvent(OutEvent::Type type) const;

    Sink m_sink;
    Layout m_layout;
    QSet<int> m_connected;

    int m_active = 0;
    int m_shown = 0;      // the slave the shared monitor shows; always connected
    int m_remote = 0;     // the slave whose window has the keyboard focus; always connected
    QPoint m_cursor;      // the virtual cursor while a slave is active, in layout coordinates
    QPoint m_returnPoint; // where the master's cursor was when control left it

    quint8 m_buttons = 0;         // physical mouse buttons held
    int m_buttonOwners[8] = {};   // which PC got each button's press
    QHash<quint32, int> m_keyOwners; // which PC got each held key's press
    Shortcut m_shortcut;
    quint32 m_modifiers = 0; // physical modifier keys held, one bit each
};

} // namespace floofy
