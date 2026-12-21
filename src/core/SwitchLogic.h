#pragma once

#include "Layout.h"
#include "OutQueue.h"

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
    // Forget held keys and buttons, e.g. when the hooks are installed again.
    void resetInput();

    int active() const { return m_active; }

    // to: where Windows would put the cursor; cursor: where it is now.
    Decision mouseMove(const QPoint &to, const QPoint &cursor);
    Decision mouseButton(quint8 button, bool down);
    Decision mouseWheel(qint16 delta, bool horizontal);
    Decision key(quint32 vk, quint32 scan, bool extended, bool down);

private:
    Decision returnToMaster();
    const SlaveScreen *connectedSlaveAt(const QPoint &point) const;
    Decision enterFromMaster(const SlaveScreen &slave, const QPoint &at, const QPoint &cursor);
    void enterSlave(const SlaveScreen &slave, const QPoint &at);
    void leaveSlave();
    OutEvent mouseEvent(OutEvent::Type type) const;

    Sink m_sink;
    Layout m_layout;
    QSet<int> m_connected;

    int m_active = 0;
    QPoint m_cursor;      // the virtual cursor while a slave is active, in layout coordinates
    QPoint m_returnPoint; // where the master's cursor was when control left it

    quint8 m_buttons = 0;         // physical mouse buttons held
    int m_buttonOwners[8] = {};   // which PC got each button's press
    QHash<quint32, int> m_keyOwners; // which PC got each held key's press
};

} // namespace floofy
