// How the master's hooks understand the events of macOS. They get them straight from here, as seeing
// real ones needs the user's permission, and the cursor stays where it is.

#include <QtTest>

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <IOKit/hidsystem/IOLLEvent.h>

#include <atomic>
#include <cmath>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "platform/mac/Displays.h"

namespace {
Displays::State s_displays;
CGPoint s_warped;
int s_warps = 0;
bool s_associated = true;
CGError testWarp(CGPoint point) { s_warped = point; ++s_warps; return kCGErrorSuccess; }
CGError testAssociate(bool on) { s_associated = on; return kCGErrorSuccess; }
}

// Displays as the test wants them.
Displays::State Displays::state() { return s_displays; }
void Displays::refresh() {}
QPoint Displays::toPixels(const CGPoint &p) { return QPoint(int(std::floor(p.x * s_displays.scale)), int(std::floor(p.y * s_displays.scale))); }
CGPoint Displays::toPoints(const QPoint &p) { return CGPointMake(p.x() / s_displays.scale, p.y() / s_displays.scale); }

#define CGWarpMouseCursorPosition testWarp
#define CGAssociateMouseAndMouseCursorPosition testAssociate
#define private public
#include "platform/InputCapture.h"
#include "platform/mac/InputHooks.mm"
#undef private

class TestMacHooks : public QObject
{
    Q_OBJECT

private:
    OutQueue m_queue;
    std::unique_ptr<InputCapture> m_capture;

    InputHooks::Private &hooks() { return *m_capture->m_hooks.d; }
    std::vector<OutEvent> sent() { return m_queue.drain(); }
    OutEvent sentOne()
    {
        const std::vector<OutEvent> events = sent();
        return events.size() == 1 ? events[0] : OutEvent{ OutEvent::Leave, -int(events.size()) };
    }

    // Each returns whether this Mac's own programs are kept from the event.
    bool move(double x, double y, double dx, double dy, CGEventType type = kCGEventMouseMoved)
    {
        const CfPtr<CGEventRef> event(CGEventCreateMouseEvent(nullptr, type, CGPointMake(x, y), kCGMouseButtonLeft));
        CGEventSetDoubleValueField(event.get(), kCGMouseEventDeltaX, dx);
        CGEventSetDoubleValueField(event.get(), kCGMouseEventDeltaY, dy);
        return hooks().takes(type, event.get());
    }
    bool click(CGEventType type, int button)
    {
        const CfPtr<CGEventRef> event(CGEventCreateMouseEvent(nullptr, type, CGPointMake(5, 5), CGMouseButton(button)));
        return hooks().takes(type, event.get());
    }
    bool key(quint16 code, bool down, CGEventFlags flags = 0)
    {
        const CfPtr<CGEventRef> event(CGEventCreateKeyboardEvent(nullptr, code, down));
        CGEventSetIntegerValueField(event.get(), kCGKeyboardEventKeyboardType, 40); // an ANSI one
        CGEventSetFlags(event.get(), flags);
        const bool modifier = flags != 0 || code == kVK_Command || code == kVK_Option || code == kVK_Control || code == kVK_Shift;
        return hooks().takes(modifier ? kCGEventFlagsChanged : down ? kCGEventKeyDown : kCGEventKeyUp, event.get());
    }
    bool scroll(bool points, int up, int left)
    {
        const CfPtr<CGEventRef> event(CGEventCreateScrollWheelEvent2(nullptr, points ? kCGScrollEventUnitPixel : kCGScrollEventUnitLine, 2, up, left, 0));
        return hooks().takes(kCGEventScrollWheel, event.get());
    }

    void enterSlave()
    {
        move(1500, 300, 0, 0);
        move(1511.99, 300, 20, 0);
        QCOMPARE(m_capture->m_logic.active(), 1);
        sent();
    }

private slots:
    // A MacBook: 1512x982 points with two pixels each. The slave stands to its right.
    void init()
    {
        s_displays = { { CGRectMake(0, 0, 1512, 982) }, 2 };
        s_warps = 0;
        s_associated = true;
        m_capture = std::make_unique<InputCapture>(&m_queue, [] {});
        Layout layout;
        layout.monitors = { QRect(0, 0, 3024, 1964) };
        layout.slaves = { SlaveScreen{ 1, QRect(3024, 0, 1920, 1080) } };
        m_capture->setLayout(layout);
        m_capture->m_connected.insert(2); // so that connecting the slave installs nothing
        m_capture->setConnected(1, true);
        sent();
    }
    void cleanup()
    {
        m_capture.reset();
        sent();
    }

    void ordinaryInputStaysHere()
    {
        QVERIFY(!move(700, 500, 3, 3));
        QVERIFY(!move(0, 500, -9, 0)); // an edge without a slave
        QVERIFY(!click(kCGEventLeftMouseDown, 0));
        QVERIFY(!click(kCGEventLeftMouseUp, 0));
        QVERIFY(!key(kVK_ANSI_A, true));
        QVERIFY(!key(kVK_ANSI_A, false));
        QVERIFY(!scroll(true, 5, 0));
        QVERIFY(sent().empty());
        QCOMPARE(s_warps, 0);
    }

    // macOS stops the cursor at the edge, so only the movement tells that it should go on.
    void theCursorCrossesTheEdge()
    {
        QVERIFY(!move(1508, 300, 0, 0));
        QVERIFY(!move(1511.99, 300, 3, 0)); // at the edge, but not beyond
        QCOMPARE(m_capture->m_logic.active(), 0);
        QVERIFY(move(1511.99, 300, 5, 0));
        const OutEvent enter = sentOne();
        QCOMPARE(enter.type, OutEvent::Enter);
        QCOMPARE(QPoint(enter.x, enter.y), QPoint(9, 600)); // 1511.99 + 5 points, in pixels
        QVERIFY(!s_associated);
        QCOMPARE(s_warped.x, 1511.5);            // the last pixel of the display
        QCOMPARE(s_warped.y, 1963 / 2.0 - 100);  // not in the corner
    }

    void movesOnTheSlaveAreInPixels()
    {
        enterSlave();
        const QPoint before = m_capture->m_logic.m_cursor;
        QVERIFY(move(1511.5, 881.5, 10, 4));
        QCOMPARE(m_capture->m_logic.m_cursor - before, QPoint(20, 8));
        // Parts of a pixel add up.
        s_displays.scale = 1.5;
        QVERIFY(move(1511.5, 881.5, 1, 0));
        QCOMPARE(m_capture->m_logic.m_cursor - before, QPoint(21, 8));
        QVERIFY(move(1511.5, 881.5, 1, 0));
        QCOMPARE(m_capture->m_logic.m_cursor - before, QPoint(23, 8));
    }

    void theCursorComesBack()
    {
        enterSlave();
        s_warps = 0;
        QVERIFY(move(1511.5, 881.5, -30, 10));
        QCOMPARE(m_capture->m_logic.active(), 0);
        QCOMPARE(s_warps, 1);
        QVERIFY(s_associated);
        QVERIFY(s_warped.x < 1512 && s_warped.x > 1480);
        QCOMPARE(s_warped.y, 310.0);
        // The next move starts there and not where the cursor was parked.
        QVERIFY(!move(s_warped.x - 2, 310, -2, 0));
        QCOMPARE(m_capture->m_logic.active(), 0);
    }

    void aSlaveThatIsGoneGivesTheMouseBack()
    {
        enterSlave();
        m_capture->setConnected(1, false);
        QVERIFY(s_associated);
        QVERIFY(!hooks().away);
        QVERIFY(!key(kVK_ANSI_A, true));
    }

    void commandCopiesOnTheSlave()
    {
        enterSlave();
        QVERIFY(key(kVK_Command, true, kCGEventFlagMaskCommand | NX_DEVICELCMDKEYMASK));
        OutEvent event = sentOne();
        QCOMPARE(int(event.vk), 0xA2); // left Ctrl
        QVERIFY(event.down);
        QVERIFY(key(kVK_ANSI_C, true));
        event = sentOne();
        QCOMPARE(int(event.vk), int('C'));
        QCOMPARE(int(event.scan), 0x2E);
        QVERIFY(key(kVK_ANSI_C, false));
        QVERIFY(!sentOne().down);
        QVERIFY(key(kVK_Command, false));
        event = sentOne();
        QCOMPARE(int(event.vk), 0xA2);
        QVERIFY(!event.down);
    }

    // Both Shift keys: each has its own bit, and the common one is still set when the first goes up.
    void modifiersAreToldApart()
    {
        enterSlave();
        key(kVK_Shift, true, kCGEventFlagMaskShift | NX_DEVICELSHIFTKEYMASK);
        key(kVK_RightShift, true, kCGEventFlagMaskShift | NX_DEVICELSHIFTKEYMASK | NX_DEVICERSHIFTKEYMASK);
        sent();
        key(kVK_Shift, false, kCGEventFlagMaskShift | NX_DEVICERSHIFTKEYMASK);
        const OutEvent event = sentOne();
        QCOMPARE(int(event.vk), 0xA0);
        QVERIFY(!event.down);
    }

    void buttonsAndWheels()
    {
        enterSlave();
        const std::pair<CGEventType, int> downs[] = { { kCGEventLeftMouseDown, 0 }, { kCGEventRightMouseDown, 1 },
                                                      { kCGEventOtherMouseDown, 2 }, { kCGEventOtherMouseDown, 3 }, { kCGEventOtherMouseDown, 4 } };
        const quint8 buttons[] = { Button::Left, Button::Right, Button::Middle, Button::X1, Button::X2 };
        for (int i = 0; i < 5; ++i) {
            QVERIFY(click(downs[i].first, downs[i].second));
            const OutEvent event = sentOne();
            QCOMPARE(event.button, buttons[i]);
            QVERIFY(event.down);
        }
        QVERIFY(click(kCGEventLeftMouseUp, 0));
        QVERIFY(!sentOne().down);

        QVERIFY(scroll(false, 1, 0)); // a notch of a wheel, away from the user
        OutEvent event = sentOne();
        QCOMPARE(int(event.delta), 120);
        QVERIFY(!event.horizontal);
        QVERIFY(scroll(true, -20, 0)); // two fingers on a trackpad
        QCOMPARE(int(sentOne().delta), -60);
        QVERIFY(scroll(true, 0, 10)); // to the left
        event = sentOne();
        QCOMPARE(int(event.delta), -30);
        QVERIFY(event.horizontal);
    }

    void aDragStaysOnItsScreen()
    {
        move(1500, 300, 0, 0);
        click(kCGEventLeftMouseDown, 0);
        QVERIFY(!move(1511.99, 300, 40, 0, kCGEventLeftMouseDragged));
        QCOMPARE(m_capture->m_logic.active(), 0);
        click(kCGEventLeftMouseUp, 0);
        QVERIFY(move(1511.99, 300, 5, 0));
        QCOMPARE(m_capture->m_logic.active(), 1);
    }

    void keysWithoutAPlaceOnWindowsStayHere()
    {
        enterSlave();
        QVERIFY(!key(kVK_Function, true, kCGEventFlagMaskSecondaryFn));
        QVERIFY(sent().empty());
    }
};

QTEST_GUILESS_MAIN(TestMacHooks)
#include "tst_machooks.moc"
