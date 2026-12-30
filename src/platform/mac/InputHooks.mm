#include "platform/InputHooks.h"

#include "CfPtr.h"
#include "Displays.h"
#include "KeyCodes.h"
#include "core/Protocol.h"
#include "platform/InputCapture.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <IOKit/hidsystem/IOLLEvent.h>

#include <atomic>
#include <cmath>
#include <future>
#include <mutex>
#include <thread>

using namespace floofy;

namespace {

constexpr double kRetrySeconds = 1; // until the user has allowed Floofy to see the input
constexpr double kParkAbove = 100;  // points, see warp()
// A trackpad and most of Apple's mice scroll by points and not by the notches of a wheel. That many
// points are as far as the 120 units that Windows has for a notch.
constexpr double kPointsPerNotch = 40;
constexpr double kNotch = 120;

constexpr CGEventMask kEvents = CGEventMaskBit(kCGEventMouseMoved)
    | CGEventMaskBit(kCGEventLeftMouseDown) | CGEventMaskBit(kCGEventLeftMouseUp) | CGEventMaskBit(kCGEventLeftMouseDragged)
    | CGEventMaskBit(kCGEventRightMouseDown) | CGEventMaskBit(kCGEventRightMouseUp) | CGEventMaskBit(kCGEventRightMouseDragged)
    | CGEventMaskBit(kCGEventOtherMouseDown) | CGEventMaskBit(kCGEventOtherMouseUp) | CGEventMaskBit(kCGEventOtherMouseDragged)
    | CGEventMaskBit(kCGEventScrollWheel)
    | CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventKeyUp) | CGEventMaskBit(kCGEventFlagsChanged);

CGPoint cursorPoint()
{
    const CfPtr<CGEventRef> event(CGEventCreate(nullptr));
    return CGEventGetLocation(event.get());
}

// The cursor stops at the edge of the displays, so where the mouse would have taken it has to be
// worked out: at an edge from the last position and the movement.
double beyondEdge(double now, double last, double movement, double low, double high)
{
    const double wanted = last + movement;
    if ((now <= low && wanted < now) || (now >= high && wanted > now))
        return wanted;
    return now;
}

CGPoint wantedPoint(const CGPoint &now, const CGPoint &last, double dx, double dy)
{
    for (const CGRect &display : Displays::state().bounds) {
        if (CGRectContainsPoint(display, now)) {
            return CGPointMake(beyondEdge(now.x, last.x, dx, CGRectGetMinX(display), CGRectGetMaxX(display) - 1),
                               beyondEdge(now.y, last.y, dy, CGRectGetMinY(display), CGRectGetMaxY(display) - 1));
        }
    }
    return now;
}

// Whether the modifier that an event is about is held now. Every one has a bit of its own.
bool isModifierDown(quint16 key, CGEventFlags flags)
{
    switch (key) {
    case kVK_Shift: return flags & NX_DEVICELSHIFTKEYMASK;
    case kVK_RightShift: return flags & NX_DEVICERSHIFTKEYMASK;
    case kVK_Control: return flags & NX_DEVICELCTLKEYMASK;
    case kVK_RightControl: return flags & NX_DEVICERCTLKEYMASK;
    case kVK_Option: return flags & NX_DEVICELALTKEYMASK;
    case kVK_RightOption: return flags & NX_DEVICERALTKEYMASK;
    case kVK_Command: return flags & NX_DEVICELCMDKEYMASK;
    case kVK_RightCommand: return flags & NX_DEVICERCMDKEYMASK;
    }
    return false;
}

quint8 buttonOf(CGEventRef event)
{
    switch (CGEventGetIntegerValueField(event, kCGMouseEventButtonNumber)) {
    case 0: return Button::Left;
    case 1: return Button::Right;
    case 2: return Button::Middle;
    case 3: return Button::X1;
    case 4: return Button::X2;
    }
    return 0;
}

} // namespace

struct InputHooks::Private
{
    InputCapture *capture = nullptr;
    std::thread thread;
    CFRunLoopRef loop = nullptr; // the thread's
    id lockObservers[2] = {};

    // On the thread only.
    bool wanted = false;
    CfPtr<CFMachPortRef> tap;
    CfPtr<CFRunLoopSourceRef> source;
    double restX = 0, restY = 0; // of moves and wheels: what was less than a pixel or a unit
    double restWheelX = 0, restWheelY = 0;

    std::mutex mutex;
    CGPoint last = {}; // where the cursor is, in points
    std::atomic<bool> away{ false };

    // Has the thread do it, soon.
    void post(void (^task)())
    {
        CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, task);
        CFRunLoopWakeUp(loop);
    }

    void open()
    {
        if (!wanted || tap)
            return;
        // The first to see the input, before any program and before macOS' own shortcuts. Not tried without
        // the permission, or macOS would ask the user every time.
        if (AXIsProcessTrusted()) {
            tap = CfPtr<CFMachPortRef>(CGEventTapCreate(kCGHIDEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault,
                                                        kEvents, onEvent, this));
        }
        if (!tap) {
            CFRunLoopTimerRef timer = CFRunLoopTimerCreateWithHandler(nullptr, CFAbsoluteTimeGetCurrent() + kRetrySeconds,
                                                                      0, 0, 0, ^(CFRunLoopTimerRef) { open(); });
            CFRunLoopAddTimer(loop, timer, kCFRunLoopCommonModes);
            CFRelease(timer);
            return;
        }
        source = CfPtr<CFRunLoopSourceRef>(CFMachPortCreateRunLoopSource(nullptr, tap.get(), 0));
        CFRunLoopAddSource(loop, source.get(), kCFRunLoopCommonModes);
        std::lock_guard<std::mutex> lock(mutex);
        last = cursorPoint();
    }

    void close()
    {
        if (!tap)
            return;
        CFRunLoopRemoveSource(loop, source.get(), kCFRunLoopCommonModes);
        CFMachPortInvalidate(tap.get());
        source.reset();
        tap.reset();
    }

    static CGEventRef onEvent(CGEventTapProxy, CGEventType type, CGEventRef event, void *info)
    {
        auto *self = static_cast<Private *>(info);
        if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
            self->capture->resetInput(); // what happened meanwhile was not seen
            CGEventTapEnable(self->tap.get(), true);
            return event;
        }
#ifndef FLOOFY_TAKES_POSTED_INPUT // only check_hooks does, as it has no hands
        // Only real, physical input is ours, not what other programs make.
        if (CGEventGetIntegerValueField(event, kCGEventSourceUnixProcessID) != 0)
            return event;
#endif
        return self->takes(type, event) ? nullptr : event;
    }

    // True: this PC's own programs must not get the event.
    bool takes(CGEventType type, CGEventRef event)
    {
        switch (type) {
        case kCGEventMouseMoved:
        case kCGEventLeftMouseDragged:
        case kCGEventRightMouseDragged:
        case kCGEventOtherMouseDragged:
            return moved(event);
        case kCGEventLeftMouseDown:
        case kCGEventRightMouseDown:
        case kCGEventOtherMouseDown:
            return clicked(buttonOf(event), true);
        case kCGEventLeftMouseUp:
        case kCGEventRightMouseUp:
        case kCGEventOtherMouseUp:
            return clicked(buttonOf(event), false);
        case kCGEventScrollWheel:
            return scrolled(event);
        case kCGEventKeyDown:
        case kCGEventKeyUp:
        case kCGEventFlagsChanged:
            return typed(type, event);
        default:
            return false;
        }
    }

    bool moved(CGEventRef event)
    {
        const double dx = CGEventGetDoubleValueField(event, kCGMouseEventDeltaX);
        const double dy = CGEventGetDoubleValueField(event, kCGMouseEventDeltaY);
        if (away) {
            // The cursor does not move now, and only the movement counts.
            const double scale = Displays::state().scale;
            const double x = dx * scale + restX, y = dy * scale + restY;
            const QPoint movement(int(std::trunc(x)), int(std::trunc(y)));
            restX = x - movement.x();
            restY = y - movement.y();
            return capture->handle([&](SwitchLogic &logic) { return logic.mouseMove(movement, QPoint(0, 0)); });
        }
        CGPoint before, now = CGEventGetLocation(event);
        {
            std::lock_guard<std::mutex> lock(mutex);
            before = last;
            last = now;
        }
        const QPoint to = Displays::toPixels(wantedPoint(now, before, dx, dy));
        restX = restY = 0;
        return capture->handle([&](SwitchLogic &logic) { return logic.mouseMove(to, Displays::toPixels(before)); });
    }

    bool clicked(quint8 button, bool down)
    {
        return button != 0 && capture->handle([&](SwitchLogic &logic) { return logic.mouseButton(button, down); });
    }

    bool scrolled(CGEventRef event)
    {
        const bool byPoints = CGEventGetIntegerValueField(event, kCGScrollWheelEventIsContinuous) != 0;
        const double unit = byPoints ? kNotch / kPointsPerNotch : kNotch;
        const double up = unit * double(CGEventGetIntegerValueField(event, byPoints ? kCGScrollWheelEventPointDeltaAxis1 : kCGScrollWheelEventDeltaAxis1));
        // Windows counts to the right here, macOS to the left.
        const double right = -unit * double(CGEventGetIntegerValueField(event, byPoints ? kCGScrollWheelEventPointDeltaAxis2 : kCGScrollWheelEventDeltaAxis2));
        const bool takenUp = turned(up, restWheelY, false);
        const bool takenRight = turned(right, restWheelX, true);
        return takenUp || takenRight || (away && up == 0 && right == 0); // the last is how a swipe begins and ends
    }

    bool turned(double units, double &rest, bool horizontal)
    {
        if (units == 0)
            return false;
        const double sum = units + rest;
        const auto delta = qint16(qBound(-32000.0, std::trunc(sum), 32000.0));
        rest = sum - std::trunc(sum);
        return capture->handle([&](SwitchLogic &logic) { return logic.mouseWheel(delta, horizontal); });
    }

    bool typed(CGEventType type, CGEventRef event)
    {
        auto code = quint16(CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode));
        if (KBGetLayoutType(SInt16(CGEventGetIntegerValueField(event, kCGKeyboardEventKeyboardType))) == kKeyboardISO)
            code = KeyCodes::swapForIso(code);
        const std::optional<KeyCodes::WindowsKey> key = KeyCodes::toWindows(code);
        if (!key)
            return false;
        const auto send = [&](bool down) {
            return capture->handle([&](SwitchLogic &logic) { return logic.key(key->vk, key->scan, key->extended, down); });
        };
        if (code == kVK_CapsLock) {
            // macOS says when it goes on or off, and not when the key goes up.
            const bool taken = send(true);
            send(false);
            return taken;
        }
        return send(type == kCGEventFlagsChanged ? isModifierDown(code, CGEventGetFlags(event)) : type == kCGEventKeyDown);
    }
};

InputHooks::InputHooks(InputCapture *capture)
    : d(std::make_unique<Private>())
{
    d->capture = capture;
    std::promise<void> ready;
    d->thread = std::thread([this, &ready] {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        d->loop = CFRunLoopGetCurrent();
        // Without anything to wait for, the loop would end at once.
        CFRunLoopSourceContext context = {};
        const CfPtr<CFRunLoopSourceRef> idle(CFRunLoopSourceCreate(nullptr, 0, &context));
        CFRunLoopAddSource(d->loop, idle.get(), kCFRunLoopCommonModes);
        ready.set_value();
        CFRunLoopRun();
        d->close();
    });
    ready.get_future().wait();

    // On the lock screen the tap sees nothing, so keys held on the way in may have been released
    // unnoticed.
    NSString *const names[] = { @"com.apple.screenIsLocked", @"com.apple.screenIsUnlocked" };
    for (int i = 0; i < 2; ++i) {
        d->lockObservers[i] = [NSDistributedNotificationCenter.defaultCenter addObserverForName:names[i] object:nil queue:nil
                                                                                     usingBlock:^(NSNotification *) { capture->resetInput(); }];
    }
}

InputHooks::~InputHooks()
{
    for (id observer : d->lockObservers)
        [NSDistributedNotificationCenter.defaultCenter removeObserver:observer];
    CFRunLoopRef loop = d->loop;
    d->post(^{ CFRunLoopStop(loop); });
    d->thread.join();
    if (d->away)
        CGAssociateMouseAndMouseCursorPosition(true);
}

void InputHooks::install()
{
    Private *p = d.get();
    d->post(^{
        p->wanted = true;
        p->open();
    });
}

void InputHooks::remove()
{
    Private *p = d.get();
    d->post(^{
        p->wanted = false;
        p->close();
    });
}

// The place to park is a corner, where most of the arrow is beyond the display. On a Mac the corners
// can have functions, so it is some way above. There, too, only the tip of the arrow can be seen.
void InputHooks::warp(const QPoint &to, bool park)
{
    CGPoint point = Displays::toPoints(to);
    if (park)
        point.y -= kParkAbove;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        d->last = point;
    }
    CGWarpMouseCursorPosition(point);
    // Without this, macOS ignores the mouse for a quarter of a second after the jump.
    CGAssociateMouseAndMouseCursorPosition(!park);
}

// Swallowing its moves does not keep the cursor where it is, but separating the two does.
void InputHooks::setAway(bool away)
{
    d->away = away;
    CGAssociateMouseAndMouseCursorPosition(!away);
}

QPoint InputHooks::cursor()
{
    return Displays::toPixels(cursorPoint());
}
