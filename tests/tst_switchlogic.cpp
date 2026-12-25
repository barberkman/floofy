#include <QtTest>

#include "core/Protocol.h"
#include "core/SwitchLogic.h"

using namespace floofy;

namespace {

constexpr quint32 kCtrl = 0xA2, kAlt = 0xA4, kRightAlt = 0xA5, kKeyA = 0x41, kF10 = 0x79;
constexpr quint32 kScanA = 0x1E;

// Master monitor at the origin, slave 1 to its right, slave 2 right of slave 1.
struct Setup
{
    std::vector<OutEvent> events;
    SwitchLogic logic{ [this](const OutEvent &event) { events.push_back(event); } };
    const QPoint park{ 1919, 1079 }; // where the master's cursor waits while a slave has control

    Setup()
    {
        Layout layout;
        layout.monitors = { QRect(0, 0, 1920, 1080) };
        layout.slaves = { { 1, QRect(1920, 0, 1920, 1080) }, { 2, QRect(3840, 0, 2560, 1440) } };
        logic.setLayout(layout);
        logic.setConnected(1, true);
        logic.setConnected(2, true);
    }

    // Pushes the cursor from (1919, 500) past the right edge: lands on slave 1 at (5, 500).
    Decision enterSlave1()
    {
        const Decision decision = logic.mouseMove(QPoint(1925, 500), QPoint(1919, 500));
        events.clear();
        return decision;
    }

    // A mouse movement while a slave has control and the master's cursor is parked.
    Decision moveBy(int dx, int dy) { return logic.mouseMove(park + QPoint(dx, dy), park); }

    Decision press(quint32 vk, quint32 scan = 0) { return logic.key(vk, scan, false, true); }
    Decision release(quint32 vk, quint32 scan = 0) { return logic.key(vk, scan, false, false); }
};

// Slave 2 shares the master's monitor, slave 1 stands to the left of it.
struct SharedSetup
{
    std::vector<OutEvent> events;
    SwitchLogic logic{ [this](const OutEvent &event) { events.push_back(event); } };
    const QPoint park{ 2559, 1439 };
    const QPoint cursor{ 100, 700 }; // the master's, while it has control

    explicit SharedSetup(const QSize &size = QSize(2560, 1440))
    {
        const QRect monitor(0, 0, 2560, 1440);
        Layout layout;
        layout.monitors = { monitor };
        layout.slaves = { { 1, QRect(-1920, 135, 1920, 1200) }, { 2, monitor, true, size } };
        logic.setLayout(layout);
        logic.setConnected(1, true);
        logic.setConnected(2, true);
        logic.setShortcut({ kF10, true, true });
    }

    Decision moveBy(int dx, int dy) { return logic.mouseMove(park + QPoint(dx, dy), park); }
    Decision press(quint32 vk, quint32 scan = 0) { return logic.key(vk, scan, false, true); }
    Decision release(quint32 vk, quint32 scan = 0) { return logic.key(vk, scan, false, false); }
};

} // namespace

class TestSwitchLogic : public QObject
{
    Q_OBJECT

private slots:
    void ordinaryMovesOnTheMasterPassThrough()
    {
        Setup s;
        const Decision decision = s.logic.mouseMove(QPoint(500, 500), QPoint(490, 500));
        QVERIFY(!decision.swallow);
        QVERIFY(!decision.warp);
        QVERIFY(s.events.empty());
        QCOMPARE(s.logic.active(), 0);

        // Pushing against an edge with no slave behind it changes nothing either.
        QVERIFY(!s.logic.mouseMove(QPoint(-5, 500), QPoint(0, 500)).swallow);
        QCOMPARE(s.logic.active(), 0);
    }

    void crossingTheSharedEdgeEntersTheSlave()
    {
        Setup s;
        const Decision decision = s.logic.mouseMove(QPoint(1925, 500), QPoint(1919, 500));
        QVERIFY(decision.swallow);
        QVERIFY(decision.warp);
        QCOMPARE(decision.warpTo, s.park);
        QCOMPARE(s.logic.active(), 1);
        QCOMPARE(s.events.size(), std::size_t(1));
        QCOMPARE(s.events[0].type, OutEvent::Enter);
        QCOMPARE(s.events[0].target, 1);
        QCOMPARE(s.events[0].x, 5);
        QCOMPARE(s.events[0].y, 500);
    }

    void diagonalMovesStillCross()
    {
        Setup s;
        // Up and to the right from the top-right corner: above the slave's screen by 3 px.
        const Decision decision = s.logic.mouseMove(QPoint(1925, -3), QPoint(1919, 0));
        QVERIFY(decision.swallow);
        QCOMPARE(s.logic.active(), 1);
        QCOMPARE(s.events[0].x, 5);
        QCOMPARE(s.events[0].y, 0);
    }

    void movesOnASlaveAreSentAndSwallowed()
    {
        Setup s;
        s.enterSlave1();
        const Decision decision = s.moveBy(10, -10);
        QVERIFY(decision.swallow);
        QVERIFY(!decision.warp);
        QCOMPARE(s.events.size(), std::size_t(1));
        QCOMPARE(s.events[0].type, OutEvent::Move);
        QCOMPARE(s.events[0].target, 1);
        QCOMPARE(s.events[0].x, 15);
        QCOMPARE(s.events[0].y, 490);

        s.events.clear();
        QVERIFY(s.moveBy(0, 0).swallow);
        QVERIFY(s.events.empty());
    }

    void crossingBackReturnsToTheMaster()
    {
        Setup s;
        s.enterSlave1();
        const Decision decision = s.moveBy(-20, 30);
        QVERIFY(decision.swallow);
        QVERIFY(decision.warp);
        QCOMPARE(decision.warpTo, QPoint(1905, 530));
        QCOMPARE(s.logic.active(), 0);
        QCOMPARE(s.events.size(), std::size_t(1));
        QCOMPARE(s.events[0].type, OutEvent::Leave);
        QCOMPARE(s.events[0].target, 1);
    }

    void crossingFromSlaveToSlave()
    {
        Setup s;
        s.enterSlave1();
        const Decision decision = s.moveBy(1920, 0);
        QVERIFY(decision.swallow);
        QVERIFY(!decision.warp); // the master's cursor stays parked
        QCOMPARE(s.logic.active(), 2);
        QCOMPARE(s.events.size(), std::size_t(2));
        QCOMPARE(s.events[0].type, OutEvent::Leave);
        QCOMPARE(s.events[0].target, 1);
        QCOMPARE(s.events[1].type, OutEvent::Enter);
        QCOMPARE(s.events[1].target, 2);
        QCOMPARE(s.events[1].x, 5);
        QCOMPARE(s.events[1].y, 500);
    }

    void aDisconnectedSlaveCannotBeEntered()
    {
        Setup s;
        s.logic.setConnected(1, false);
        QVERIFY(!s.logic.mouseMove(QPoint(1925, 500), QPoint(1919, 500)).swallow);
        QCOMPARE(s.logic.active(), 0);
        QVERIFY(s.events.empty());

        // From slave 1 towards a disconnected slave 2: stopped at slave 1's edge.
        s.logic.setConnected(1, true);
        s.logic.setConnected(2, false);
        s.enterSlave1();
        s.moveBy(3000, 0);
        QCOMPARE(s.logic.active(), 1);
        QCOMPARE(s.events.back().type, OutEvent::Move);
        QCOMPARE(s.events.back().x, 1919);
    }

    void edgesWithNoNeighbourBlock()
    {
        Setup s;
        s.enterSlave1();
        s.moveBy(0, -600);
        QCOMPARE(s.logic.active(), 1);
        QCOMPARE(s.events.back().x, 5);
        QCOMPARE(s.events.back().y, 0);
    }

    void noSwitchWhileAMouseButtonIsHeld()
    {
        Setup s;
        // Dragging on the master against the shared edge stays on the master.
        QVERIFY(!s.logic.mouseButton(Button::Left, true).swallow);
        QVERIFY(!s.logic.mouseMove(QPoint(1925, 500), QPoint(1919, 500)).swallow);
        QCOMPARE(s.logic.active(), 0);
        QVERIFY(!s.logic.mouseButton(Button::Left, false).swallow);
        QVERIFY(s.events.empty());

        // Dragging on the slave against the shared edge stays on the slave.
        s.enterSlave1();
        QVERIFY(s.logic.mouseButton(Button::Left, true).swallow);
        QCOMPARE(s.events.back().type, OutEvent::Button);
        QCOMPARE(s.events.back().button, quint8(Button::Left));
        QCOMPARE(s.events.back().down, true);
        QCOMPARE(s.events.back().x, 5);
        QCOMPARE(s.events.back().y, 500);
        s.moveBy(-50, 0);
        QCOMPARE(s.logic.active(), 1);
        QCOMPARE(s.events.back().x, 0);
        QVERIFY(s.logic.mouseButton(Button::Left, false).swallow);
        QCOMPARE(s.events.back().down, false);
        s.moveBy(-50, 0);
        QCOMPARE(s.logic.active(), 0);
    }

    void wheelGoesToWhoeverHasControl()
    {
        Setup s;
        QVERIFY(!s.logic.mouseWheel(120, false).swallow);
        QVERIFY(s.events.empty());
        s.enterSlave1();
        QVERIFY(s.logic.mouseWheel(-120, true).swallow);
        QCOMPARE(s.events.back().type, OutEvent::Wheel);
        QCOMPARE(s.events.back().delta, qint16(-120));
        QCOMPARE(s.events.back().horizontal, true);
    }

    void keysGoToWhoeverHasControl()
    {
        Setup s;
        QVERIFY(!s.press(kKeyA, kScanA).swallow);
        QVERIFY(!s.release(kKeyA, kScanA).swallow);
        QVERIFY(s.events.empty());

        s.enterSlave1();
        QVERIFY(s.press(kKeyA, kScanA).swallow);
        QCOMPARE(s.events.back().type, OutEvent::Key);
        QCOMPARE(s.events.back().target, 1);
        QCOMPARE(s.events.back().scan, quint16(kScanA));
        QCOMPARE(s.events.back().vk, quint16(kKeyA));
        QCOMPARE(s.events.back().down, true);
        QVERIFY(s.release(kKeyA, kScanA).swallow);
        QCOMPARE(s.events.back().down, false);
    }

    void theMadeUpCtrlOfAltGrIsNotForwarded()
    {
        Setup s;
        s.enterSlave1();
        QVERIFY(s.press(kCtrl, 0x21D).swallow); // swallowed on the master, but not sent
        QVERIFY(s.events.empty());
        QVERIFY(s.press(0xA5, 0x38).swallow);   // the right Alt itself goes through
        QCOMPARE(s.events.size(), std::size_t(1));
        QCOMPARE(s.events[0].scan, quint16(0x38));
    }

    void aKeyIsReleasedWhereItWasPressed()
    {
        Setup s;
        // Pressed on the master, released after crossing: the master gets the release.
        s.press(kKeyA, kScanA);
        s.enterSlave1();
        QVERIFY(!s.release(kKeyA, kScanA).swallow);
        QVERIFY(s.events.empty());

        // Pressed on the slave, released after returning: the slave already let go on Leave,
        // and the master must not see a release for a press it never got.
        s.press(kKeyA, kScanA);
        s.moveBy(-50, 0);
        QCOMPARE(s.logic.active(), 0);
        s.events.clear();
        QVERIFY(s.release(kKeyA, kScanA).swallow);
        QVERIFY(s.events.empty());
    }

    void losingTheActiveSlaveReturnsControl()
    {
        Setup s;
        s.enterSlave1();
        Decision decision = s.logic.setConnected(1, false);
        QVERIFY(decision.warp);
        QCOMPARE(decision.warpTo, QPoint(1919, 500));
        QCOMPARE(s.logic.active(), 0);
        QVERIFY(!s.logic.setConnected(2, false).warp); // not the active one

        // The same when the active slave is removed from the layout.
        Setup t;
        t.enterSlave1();
        Layout withoutSlave1;
        withoutSlave1.monitors = { QRect(0, 0, 1920, 1080) };
        withoutSlave1.slaves = { { 2, QRect(1920, 0, 2560, 1440) } };
        decision = t.logic.setLayout(withoutSlave1);
        QVERIFY(decision.warp);
        QCOMPARE(t.logic.active(), 0);
    }

    void keysGoToTheRemoteDesktopWithTheFocus()
    {
        Setup s;
        s.logic.setConnected(3, true); // not in the layout
        s.logic.setRemote(3);
        QCOMPARE(s.press(kKeyA, kScanA).swallow, true);
        QCOMPARE(s.release(kKeyA, kScanA).swallow, true);
        QCOMPARE(int(s.events.size()), 2);
        QCOMPARE(s.events[0].type, OutEvent::Key);
        QCOMPARE(s.events[0].target, 3);
        QCOMPARE(s.events[0].down, true);
        QCOMPARE(s.events[1].target, 3);
        QCOMPARE(s.events[1].down, false);
        // The window handles the mouse itself.
        QCOMPARE(s.logic.mouseMove(QPoint(500, 500), QPoint(400, 500)).swallow, false);
        QCOMPARE(s.logic.mouseButton(Button::Left, true).swallow, false);
        QCOMPARE(s.logic.mouseButton(Button::Left, false).swallow, false);
        QCOMPARE(s.logic.mouseWheel(120, false).swallow, false);
        QCOMPARE(int(s.events.size()), 2);
        QCOMPARE(s.logic.active(), 0);

        s.logic.setRemote(0);
        QCOMPARE(s.press(kKeyA, kScanA).swallow, false);
        QCOMPARE(int(s.events.size()), 2);
    }

    // The key that brought the focus there or away again belongs to where it was pressed.
    void aKeyHeldWhileTheFocusChanges()
    {
        Setup s;
        s.logic.setConnected(3, true);
        QCOMPARE(s.press(kAlt).swallow, false);
        s.logic.setRemote(3);
        QCOMPARE(s.release(kAlt).swallow, false);
        QVERIFY(s.events.empty());

        QCOMPARE(s.press(kCtrl).swallow, true);
        QCOMPARE(int(s.events.size()), 1);
        s.logic.setRemote(0); // the slave lets go of its keys on Leave
        QCOMPARE(s.release(kCtrl).swallow, true);
        QCOMPARE(int(s.events.size()), 1);
    }

    void aSlaveInControlGetsTheKeysBeforeARemoteDesktop()
    {
        Setup s;
        s.logic.setConnected(3, true);
        s.logic.setRemote(3);
        s.enterSlave1();
        s.press(kKeyA, kScanA);
        s.release(kKeyA, kScanA);
        QCOMPARE(int(s.events.size()), 2);
        QCOMPARE(s.events[0].target, 1);
        QCOMPARE(s.events[1].target, 1);
    }

    void aLostRemoteDesktopGetsNoKeys()
    {
        Setup s;
        s.logic.setRemote(3); // not connected
        QCOMPARE(s.press(kKeyA, kScanA).swallow, false);
        QCOMPARE(s.release(kKeyA, kScanA).swallow, false);
        s.logic.setConnected(3, true);
        s.logic.setRemote(3);
        s.logic.setConnected(3, false);
        QCOMPARE(s.press(kKeyA, kScanA).swallow, false);
        QVERIFY(s.events.empty());
    }

    void theShortcutAsksForTheSwitchOnce()
    {
        SharedSetup s;
        QVERIFY(!s.press(kCtrl).swallow);
        QVERIFY(!s.press(kAlt).swallow);
        const Decision decision = s.press(kF10);
        QVERIFY(decision.swallow);
        QVERIFY(decision.switchMonitor);
        QCOMPARE(s.logic.active(), 0); // control moves with show(), once the monitor has switched

        // Held down it repeats; neither that nor the release reaches anyone.
        const Decision repeated = s.press(kF10);
        QVERIFY(repeated.swallow);
        QVERIFY(!repeated.switchMonitor);
        s.logic.show(2, s.cursor);
        s.events.clear();
        QVERIFY(s.release(kF10).swallow);
        QVERIFY(s.events.empty());

        // The master got the modifiers, so it gets their releases.
        QVERIFY(!s.release(kAlt).swallow);
        QVERIFY(!s.release(kCtrl).swallow);
        QVERIFY(s.events.empty());
    }

    void theShortcutWorksWhileASlaveHasControl()
    {
        SharedSetup s;
        s.logic.show(2, s.cursor);
        s.press(kCtrl);
        s.press(kAlt);
        s.events.clear();
        QVERIFY(s.press(kF10).switchMonitor);
        QVERIFY(s.events.empty()); // the slave does not see the key
        // Again, with the modifiers still held.
        s.release(kF10);
        QVERIFY(s.press(kF10).switchMonitor);
    }

    void otherCombinationsAreNotTheShortcut()
    {
        SharedSetup s;
        QVERIFY(!s.press(kF10).swallow); // no modifiers
        s.release(kF10);
        s.press(kCtrl);
        QVERIFY(!s.press(kF10).swallow); // only one of them
        s.release(kF10);
        s.press(kAlt);
        s.press(0xA0); // and Shift
        QVERIFY(!s.press(kF10).swallow);
        s.release(kF10);
        s.release(0xA0);
        QVERIFY(s.press(kF10).switchMonitor);

        // AltGr looks like Ctrl+Alt but types characters.
        SharedSetup t;
        t.press(kCtrl, 0x21D);
        t.press(kRightAlt, 0x38);
        QVERIFY(!t.press(kF10).swallow);
    }

    void theShortcutPassesThroughWithoutASharedSlave()
    {
        SharedSetup s;
        s.logic.setConnected(2, false);
        s.press(kCtrl);
        s.press(kAlt);
        QVERIFY(!s.press(kF10).swallow);

        Setup t; // no slave shares the monitor
        t.logic.setShortcut({ kF10, true, true });
        t.press(kCtrl);
        t.press(kAlt);
        QVERIFY(!t.press(kF10).swallow);
    }

    void forgottenModifiersDoNotCount()
    {
        SharedSetup s;
        s.press(kCtrl);
        s.press(kAlt);
        s.logic.resetInput(); // e.g. released on the lock screen, where the hook sees nothing
        QVERIFY(!s.press(kF10).swallow);
    }

    void showingTheSharedSlaveMovesControl()
    {
        SharedSetup s;
        Decision decision = s.logic.show(2, s.cursor);
        QVERIFY(decision.warp);
        QCOMPARE(decision.warpTo, s.park);
        QCOMPARE(s.logic.active(), 2);
        QCOMPARE(s.events.size(), std::size_t(1));
        QCOMPARE(s.events[0].type, OutEvent::Enter);
        QCOMPARE(s.events[0].target, 2);
        QCOMPARE(QPoint(s.events[0].x, s.events[0].y), QRect(0, 0, 2560, 1440).center());

        decision = s.logic.show(0, s.park);
        QVERIFY(decision.warp);
        QCOMPARE(decision.warpTo, s.cursor);
        QCOMPARE(s.logic.active(), 0);
        QCOMPARE(s.events.back().type, OutEvent::Leave);
        QCOMPARE(s.events.back().target, 2);
    }

    void showingFromTheNeighbourTakesControlFromIt()
    {
        SharedSetup s;
        s.logic.mouseMove(QPoint(-5, 700), QPoint(0, 700));
        QCOMPARE(s.logic.active(), 1);
        s.events.clear();
        QVERIFY(!s.logic.show(2, s.park).warp); // the master's cursor stays parked
        QCOMPARE(s.logic.active(), 2);
        QCOMPARE(s.events.size(), std::size_t(2));
        QCOMPARE(s.events[0].type, OutEvent::Leave);
        QCOMPARE(s.events[0].target, 1);
        QCOMPARE(s.events[1].type, OutEvent::Enter);
        QCOMPARE(s.events[1].target, 2);

        // And back to the master from the neighbour.
        s.moveBy(-2000, 0);
        QCOMPARE(s.logic.active(), 1);
        QVERIFY(s.logic.show(0, s.park).warp);
        QCOMPARE(s.logic.active(), 0);
    }

    void theNeighboursEdgeLeadsToTheShownPc()
    {
        // The master is shown: the shared slave cannot be reached by crossing.
        SharedSetup s;
        s.logic.mouseMove(QPoint(-5, 700), QPoint(0, 700));
        QCOMPARE(s.logic.active(), 1);
        QVERIFY(s.moveBy(20, 0).warp);
        QCOMPARE(s.logic.active(), 0);

        // The slave is shown: the same edge, both ways, belongs to it.
        s.logic.show(2, s.cursor);
        s.moveBy(-1300, 0);
        QCOMPARE(s.logic.active(), 1);
        QVERIFY(!s.moveBy(50, 0).warp);
        QCOMPARE(s.logic.active(), 2);
        QCOMPARE(s.events.back().type, OutEvent::Enter);
        QCOMPARE(s.events.back().target, 2);

        // Losing the neighbour leaves control on the master, whose monitor shows the slave:
        // the next move goes to the slave.
        s.moveBy(-1300, 0);
        QCOMPARE(s.logic.active(), 1);
        s.logic.setConnected(1, false);
        QCOMPARE(s.logic.active(), 0);
        s.logic.mouseMove(s.cursor + QPoint(1, 0), s.cursor);
        QCOMPARE(s.logic.active(), 2);
    }

    void losingTheShownSlaveReturnsControl()
    {
        SharedSetup s;
        s.logic.show(2, s.cursor);
        const Decision decision = s.logic.setConnected(2, false);
        QVERIFY(decision.warp);
        QCOMPARE(s.logic.active(), 0);

        // Connected again it is not shown, so ordinary moves stay on the master.
        s.logic.setConnected(2, true);
        QVERIFY(!s.logic.mouseMove(QPoint(200, 700), QPoint(190, 700)).swallow);
        QCOMPARE(s.logic.active(), 0);

        // A slave that is not connected cannot be shown.
        s.logic.setConnected(2, false);
        s.logic.show(2, s.cursor);
        QCOMPARE(s.logic.active(), 0);
    }

    void aSharedSlaveMayHaveAnotherResolution()
    {
        SharedSetup s(QSize(1280, 720));
        s.logic.show(2, s.cursor);
        s.moveBy(5000, 5000);
        QCOMPARE(s.logic.active(), 2);
        QCOMPARE(s.events.back().x, 1279);
        QCOMPARE(s.events.back().y, 719);
    }
};

QTEST_APPLESS_MAIN(TestSwitchLogic)
#include "tst_switchlogic.moc"
