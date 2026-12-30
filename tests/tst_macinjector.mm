// What the slave's hands do with the master's input on a Mac. The events are looked at here instead of
// being posted: that needs the user's permission, and would click on things.

#include <QtTest>

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <IOKit/hidsystem/IOLLEvent.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <vector>

#include "platform/mac/CfPtr.h"
#include "platform/mac/Displays.h"

namespace {
Displays::State s_displays;
std::vector<CfPtr<CGEventRef>> s_posted;
void testPost(CGEventTapLocation, CGEventRef event) { s_posted.push_back(CfPtr<CGEventRef>(CGEventCreateCopy(event))); }
}

Displays::State Displays::state() { return s_displays; }

#define CGEventPost testPost
#include "platform/mac/InputInjector.mm"

class TestMacInjector : public QObject
{
    Q_OBJECT

private:
    // The one event that was posted since the last call, or null.
    CGEventRef m_event = nullptr;
    std::vector<CfPtr<CGEventRef>> m_kept;
    bool takeOne()
    {
        m_kept = std::exchange(s_posted, {});
        m_event = m_kept.empty() ? nullptr : m_kept.back().get(); // moves come before what they belong to
        return m_event;
    }
    CGEventType type() const { return CGEventGetType(m_event); }
    int field(CGEventField field) const { return int(CGEventGetIntegerValueField(m_event, field)); }

private slots:
    void init()
    {
        s_displays = { { CGRectMake(0, 0, 1512, 982) }, 2 };
        s_posted.clear();
    }

    void positionsArePixelsOfTheDesktop()
    {
        InputInjector injector;
        injector.move(0, 0);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventMouseMoved);
        QCOMPARE(CGEventGetLocation(m_event).x, 0.25);
        injector.move(3023, 1963); // the last pixel
        QVERIFY(takeOne());
        QCOMPARE(CGEventGetLocation(m_event).x, 1511.75);
        QCOMPARE(CGEventGetLocation(m_event).y, 981.75);
        injector.move(99999, 99999); // never beyond the displays
        QVERIFY(takeOne());
        QVERIFY(CGEventGetLocation(m_event).x < 1512);

        // A second display to the left: the desktop begins there.
        s_displays = { { CGRectMake(0, 0, 1920, 1080), CGRectMake(-1280, 200, 1280, 800) }, 1 };
        injector.move(1280, 0);
        QVERIFY(takeOne());
        QCOMPARE(CGEventGetLocation(m_event).x, 0.5);
        QCOMPARE(CGEventGetLocation(m_event).y, 0.5);
    }

    void clicksCount()
    {
        InputInjector injector;
        const auto click = [&](int x) {
            injector.button(Button::Left, true, x, 100);
            takeOne();
            const int count = field(kCGMouseEventClickState);
            const bool down = type() == kCGEventLeftMouseDown;
            injector.button(Button::Left, false, x, 100);
            takeOne();
            return down && type() == kCGEventLeftMouseUp && field(kCGMouseEventClickState) == count ? count : -1;
        };
        QCOMPARE(click(100), 1);
        QCOMPARE(click(102), 2); // a double click
        QCOMPARE(click(102), 3);
        QCOMPARE(click(300), 1); // somewhere else
        QTest::qWait(int(NSEvent.doubleClickInterval * 1000) + 50);
        QCOMPARE(click(300), 1); // too late
    }

    void movesWithAButtonDrag()
    {
        InputInjector injector;
        injector.button(Button::Left, true, 100, 100);
        injector.move(140, 100);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventLeftMouseDragged);
        QCOMPARE(field(kCGMouseEventDeltaX), 20);
        injector.button(Button::Left, false, 140, 100);
        injector.move(150, 100);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventMouseMoved);
        injector.button(Button::X1, true, 150, 100);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventOtherMouseDown);
        QCOMPARE(field(kCGMouseEventButtonNumber), 3);
    }

    void ctrlOfAPcIsCommand()
    {
        InputInjector injector;
        injector.key(0x1D, 0xA2, true, false); // left Ctrl
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventFlagsChanged);
        QCOMPARE(field(kCGKeyboardEventKeycode), int(kVK_Command));
        QVERIFY(CGEventGetFlags(m_event) & kCGEventFlagMaskCommand);
        injector.key(0x2E, 'C', true, false);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventKeyDown);
        QCOMPARE(field(kCGKeyboardEventKeycode), int(kVK_ANSI_C));
        QVERIFY(CGEventGetFlags(m_event) & kCGEventFlagMaskCommand);
        QCOMPARE(field(kCGKeyboardEventAutorepeat), 0);
        injector.key(0x2E, 'C', true, false); // still held
        QVERIFY(takeOne());
        QCOMPARE(field(kCGKeyboardEventAutorepeat), 1);
        injector.key(0x2E, 'C', false, false);
        injector.key(0x1D, 0xA2, false, false);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventFlagsChanged);
        QVERIFY(!(CGEventGetFlags(m_event) & kCGEventFlagMaskCommand));
        injector.key(0x1E, 'A', true, false);
        QVERIFY(takeOne());
        QVERIFY(!(CGEventGetFlags(m_event) & kCGEventFlagMaskCommand));
    }

    void wheels()
    {
        InputInjector injector;
        injector.wheel(120, false, 100, 100);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventScrollWheel);
        QCOMPARE(field(kCGScrollWheelEventPointDeltaAxis1), 40);
        injector.wheel(120, true, 100, 100); // to the right
        QVERIFY(takeOne());
        QCOMPARE(field(kCGScrollWheelEventPointDeltaAxis2), -40);
        // Less than a point is kept for later.
        s_posted.clear();
        injector.wheel(2, false, 100, 100);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventMouseMoved);
        injector.wheel(2, false, 100, 100);
        QVERIFY(takeOne());
        QCOMPARE(type(), kCGEventScrollWheel);
        QCOMPARE(field(kCGScrollWheelEventPointDeltaAxis1), 1);
    }

    // The connection may be lost with keys held down.
    void leavingReleasesEverything()
    {
        InputInjector injector;
        injector.key(0x1D, 0xA2, true, false);
        injector.key(0x1E, 'A', true, false);
        injector.button(Button::Right, true, 100, 100);
        s_posted.clear();
        injector.leave();
        QSet<int> keys;
        int buttons = 0;
        for (const CfPtr<CGEventRef> &event : s_posted) {
            m_event = event.get();
            if (type() == kCGEventRightMouseUp)
                ++buttons;
            else if (type() == kCGEventKeyUp || (type() == kCGEventFlagsChanged && !(CGEventGetFlags(m_event) & kCGEventFlagMaskCommand)))
                keys.insert(field(kCGKeyboardEventKeycode));
        }
        QCOMPARE(keys, QSet<int>({ kVK_Command, kVK_ANSI_A }));
        QCOMPARE(buttons, 1);
        s_posted.clear();
        injector.leave();
        QVERIFY(s_posted.empty());
    }
};

QTEST_GUILESS_MAIN(TestMacInjector)
#include "tst_macinjector.moc"
