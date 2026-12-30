#include "platform/InputInjector.h"

#include "CfPtr.h"
#include "Displays.h"
#include "KeyCodes.h"
#include "core/Protocol.h"

#include <QElapsedTimer>
#include <QSet>

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <IOKit/hidsystem/IOLLEvent.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

#include <algorithm>
#include <cmath>
#include <iterator>

using namespace floofy;

namespace {

constexpr double kPointsPerNotch = 40; // as in InputHooks.mm
constexpr double kNotch = 120;
constexpr double kClickDistance = 4; // points; a second click farther away is not a double click

struct Modifier { quint16 key; CGEventFlags flags; };
// What a program gets to see of each: which kind it is, and which of the two keys.
constexpr Modifier kModifiers[] = {
    { kVK_Shift, kCGEventFlagMaskShift | NX_DEVICELSHIFTKEYMASK },
    { kVK_RightShift, kCGEventFlagMaskShift | NX_DEVICERSHIFTKEYMASK },
    { kVK_Control, kCGEventFlagMaskControl | NX_DEVICELCTLKEYMASK },
    { kVK_RightControl, kCGEventFlagMaskControl | NX_DEVICERCTLKEYMASK },
    { kVK_Option, kCGEventFlagMaskAlternate | NX_DEVICELALTKEYMASK },
    { kVK_RightOption, kCGEventFlagMaskAlternate | NX_DEVICERALTKEYMASK },
    { kVK_Command, kCGEventFlagMaskCommand | NX_DEVICELCMDKEYMASK },
    { kVK_RightCommand, kCGEventFlagMaskCommand | NX_DEVICERCMDKEYMASK },
};

struct ButtonEvents { CGMouseButton button; CGEventType down, up, dragged; };
// By floofy::Button.
constexpr ButtonEvents kButtons[] = {
    { kCGMouseButtonLeft, kCGEventMouseMoved, kCGEventMouseMoved, kCGEventMouseMoved }, // none
    { kCGMouseButtonLeft, kCGEventLeftMouseDown, kCGEventLeftMouseUp, kCGEventLeftMouseDragged },
    { kCGMouseButtonRight, kCGEventRightMouseDown, kCGEventRightMouseUp, kCGEventRightMouseDragged },
    { kCGMouseButtonCenter, kCGEventOtherMouseDown, kCGEventOtherMouseUp, kCGEventOtherMouseDragged },
    { CGMouseButton(3), kCGEventOtherMouseDown, kCGEventOtherMouseUp, kCGEventOtherMouseDragged },
    { CGMouseButton(4), kCGEventOtherMouseDown, kCGEventOtherMouseUp, kCGEventOtherMouseDragged },
};

} // namespace

struct InputInjector::Private
{
    CfPtr<CGEventSourceRef> source{ CGEventSourceCreate(kCGEventSourceStateHIDSystemState) };
    QSet<quint16> keysDown; // the Mac's codes
    quint8 buttonsDown = 0;
    CGPoint cursor = {};
    double restX = 0, restY = 0; // of the wheels: what was less than a point

    // macOS leaves it to whoever makes the clicks to say which belong together.
    int clicks = 0;
    int clickedButton = 0;
    CGPoint clickedAt = {};
    QElapsedTimer sinceClick;

    Private() { CGEventSourceSetLocalEventsSuppressionInterval(source.get(), 0); }

    CGEventFlags flags() const
    {
        CGEventFlags flags = 0;
        for (const Modifier &modifier : kModifiers) {
            if (keysDown.contains(modifier.key))
                flags |= modifier.flags;
        }
        return flags;
    }

    void post(CGEventRef event) const
    {
        // Arrows and the like have marks of their own.
        const CGEventFlags own = CGEventGetFlags(event) & (kCGEventFlagMaskNumericPad | kCGEventFlagMaskSecondaryFn);
        CGEventSetFlags(event, own | flags());
        CGEventPost(kCGHIDEventTap, event);
    }

    int heldButton() const
    {
        for (int button = Button::Left; button <= Button::X2; ++button) {
            if (buttonsDown & (1u << button))
                return button;
        }
        return 0;
    }

    // pixel: from the top-left corner of the whole desktop.
    void move(int x, int y)
    {
        CGRect desktop = CGRectNull;
        const Displays::State displays = Displays::state();
        for (const CGRect &bounds : displays.bounds)
            desktop = CGRectUnion(desktop, bounds);
        if (CGRectIsNull(desktop))
            return;
        // The middle of the pixel. Beyond the displays the cursor would stop somewhere else.
        const CGPoint to = CGPointMake(qBound(CGRectGetMinX(desktop), CGRectGetMinX(desktop) + (x + 0.5) / displays.scale, CGRectGetMaxX(desktop) - 0.01),
                                       qBound(CGRectGetMinY(desktop), CGRectGetMinY(desktop) + (y + 0.5) / displays.scale, CGRectGetMaxY(desktop) - 0.01));
        const ButtonEvents &held = kButtons[heldButton()];
        const CfPtr<CGEventRef> event(CGEventCreateMouseEvent(source.get(), held.dragged, to, held.button));
        // Some programs, such as games, only look at the movement.
        CGEventSetIntegerValueField(event.get(), kCGMouseEventDeltaX, llround(to.x - cursor.x));
        CGEventSetIntegerValueField(event.get(), kCGMouseEventDeltaY, llround(to.y - cursor.y));
        if (buttonsDown)
            CGEventSetIntegerValueField(event.get(), kCGMouseEventClickState, clicks);
        cursor = to;
        post(event.get());
    }

    void button(int button, bool down)
    {
        if (button < Button::Left || button > Button::X2)
            return;
        if (down) {
            const bool again = button == clickedButton && sinceClick.isValid()
                && sinceClick.elapsed() < NSEvent.doubleClickInterval * 1000
                && std::abs(cursor.x - clickedAt.x) <= kClickDistance && std::abs(cursor.y - clickedAt.y) <= kClickDistance;
            clicks = again ? clicks + 1 : 1;
            clickedButton = button;
            clickedAt = cursor;
            sinceClick.start();
            buttonsDown |= quint8(1u << button);
        } else {
            buttonsDown &= quint8(~(1u << button));
        }
        const ButtonEvents &events = kButtons[button];
        const CfPtr<CGEventRef> event(CGEventCreateMouseEvent(source.get(), down ? events.down : events.up, cursor, events.button));
        CGEventSetIntegerValueField(event.get(), kCGMouseEventClickState, button == clickedButton ? clicks : 1);
        post(event.get());
    }

    void key(quint16 code, bool down)
    {
        const bool repeats = down && keysDown.contains(code);
        if (down)
            keysDown.insert(code);
        else
            keysDown.remove(code);
        const CfPtr<CGEventRef> event(CGEventCreateKeyboardEvent(source.get(), code, down));
        const bool modifier = std::any_of(std::begin(kModifiers), std::end(kModifiers), [code](const Modifier &m) { return m.key == code; });
        if (modifier) {
            if (repeats)
                return; // macOS does not repeat these
            CGEventSetType(event.get(), kCGEventFlagsChanged);
        } else if (repeats) {
            CGEventSetIntegerValueField(event.get(), kCGKeyboardEventAutorepeat, 1);
        }
        post(event.get());
    }
};

InputInjector::InputInjector(QObject *parent)
    : QObject(parent)
    , d(std::make_unique<Private>())
{
}

InputInjector::~InputInjector() = default;

void InputInjector::enter(int x, int y)
{
    // Input like this alone would not switch a sleeping display on.
    static IOPMAssertionID activity = kIOPMNullAssertionID;
    IOPMAssertionDeclareUserActivity(CFSTR("Floofy"), kIOPMUserActiveLocal, &activity);
    move(x, y);
}

void InputInjector::move(int x, int y)
{
    @autoreleasepool {
        d->move(x, y);
    }
}

// The click carries the cursor position, so it lands where the master clicked even when the
// last move is still on its way.
void InputInjector::button(int button, bool down, int x, int y)
{
    @autoreleasepool {
        d->move(x, y);
        d->button(button, down);
    }
}

void InputInjector::wheel(int delta, bool horizontal, int x, int y)
{
    @autoreleasepool {
        d->move(x, y);
        double &rest = horizontal ? d->restX : d->restY;
        const double points = delta * kPointsPerNotch / kNotch + rest;
        const auto whole = int32_t(std::trunc(points));
        rest = points - whole;
        if (whole == 0)
            return;
        // Windows counts to the right here, macOS to the left.
        const CfPtr<CGEventRef> event(CGEventCreateScrollWheelEvent2(d->source.get(), kCGScrollEventUnitPixel, 2,
                                                                     horizontal ? 0 : whole, horizontal ? -whole : 0, 0));
        d->post(event.get());
    }
}

void InputInjector::key(int scan, int vk, bool down, bool extended)
{
    @autoreleasepool {
        std::optional<quint16> code = KeyCodes::toMac(scan, vk, extended);
        if (!code)
            return;
        if (KBGetLayoutType(LMGetKbdType()) == kKeyboardISO)
            code = KeyCodes::swapForIso(*code);
        d->key(*code, down);
    }
}

void InputInjector::leave()
{
    @autoreleasepool {
        const QSet<quint16> keys = d->keysDown;
        for (quint16 code : keys)
            d->key(code, false);
        for (int button = Button::Left; button <= Button::X2; ++button) {
            if (d->buttonsDown & (1u << button))
                d->button(button, false);
        }
    }
}
