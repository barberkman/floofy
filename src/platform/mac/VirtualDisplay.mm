#include "platform/VirtualDisplay.h"

#include "CfPtr.h"
#include "LockScreen.h"

#include <QDebug>
#include <QRect>
#include <QSize>

#import <AppKit/AppKit.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <vector>

using floofy::ViewRequest;
namespace ViewMode = floofy::ViewMode;
namespace DisplayStatus = floofy::DisplayStatus;

// What macOS has for this is not in its headers, so it can be gone or different in any new version.
// Nothing here refers to these classes themselves: they are looked up by their names when needed.
@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(uint32_t)width height:(uint32_t)height refreshRate:(double)refreshRate; // in points
@end

@interface CGVirtualDisplaySettings : NSObject
@property (nonatomic) uint32_t hiDPI;
@property (nonatomic, copy) NSArray *modes;
@end

@interface CGVirtualDisplayDescriptor : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic) uint32_t maxPixelsWide;
@property (nonatomic) uint32_t maxPixelsHigh;
@property (nonatomic) CGSize sizeInMillimeters;
@property (nonatomic) uint32_t vendorID;
@property (nonatomic) uint32_t productID;
@property (nonatomic) uint32_t serialNum;
@property (nonatomic) CGPoint redPrimary, greenPrimary, bluePrimary, whitePoint;
@property (nonatomic, strong) dispatch_queue_t queue;
@property (nonatomic, copy) void (^terminationHandler)(id, id);
@end

@interface CGVirtualDisplay : NSObject
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor *)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings *)settings;
@property (nonatomic, readonly) uint32_t displayID;
@end

namespace {

constexpr int kLookMs = 1000;    // how often to see whether everything is still as it should be
constexpr int kPollMs = 50;      // while waiting for macOS
constexpr int kArrivalMs = 3000; // until a display, a mode or an arrangement must be there
constexpr int kAttempts = 3;     // every one may make the screens flicker
constexpr int kUnlockedMs = 3000; // after the lock screen, until displays can be changed again
constexpr double kFps = 60;      // as many as are sent to the master
constexpr QSize kLargest(4096, 2304); // more is not sent, see VideoEncoder.mm
constexpr int kRetinaPercent = 150;   // macOS has only once and twice the size; from here on it is twice

void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

bool waitUntil(int timeoutMs, const std::function<bool()> &condition)
{
    for (int waited = 0; !condition(); waited += kPollMs) {
        if (waited >= timeoutMs)
            return false;
        sleepMs(kPollMs);
    }
    return true;
}

std::vector<CGDirectDisplayID> onlineDisplays()
{
    CGDirectDisplayID ids[16];
    uint32_t count = 0;
    CGGetOnlineDisplayList(16, ids, &count);
    return std::vector<CGDirectDisplayID>(ids, ids + count);
}

// The display, while there is one.
class Display
{
public:
    ~Display() { hide(); }

    bool isShown() const { return m_display != nil; }

    bool show(const ViewRequest &view)
    {
        const bool retina = view.scale >= kRetinaPercent;
        const QSize pixels = QSize(view.width, view.height).boundedTo(kLargest);
        const QSize points = retina ? pixels / 2 : pixels;
        if (!m_display && !create())
            return false;
        m_mode = view.mode;
        if (points != m_points || retina != m_retina) {
            CGVirtualDisplaySettings *settings = [[NSClassFromString(@"CGVirtualDisplaySettings") alloc] init];
            settings.hiDPI = retina;
            settings.modes = @[ [[NSClassFromString(@"CGVirtualDisplayMode") alloc] initWithWidth:uint32_t(points.width())
                                                                                           height:uint32_t(points.height())
                                                                                      refreshRate:kFps] ];
            if (![m_display applySettings:settings]) {
                qWarning() << "macOS refused a virtual display of" << pixels;
                return false;
            }
            m_points = points;
            m_retina = retina;
        }
        return isArranged() || arrange();
    }

    // True when nothing had to be done, or it could be.
    bool keep()
    {
        return !*m_terminated && (isArranged() || arrange());
    }

    void hide()
    {
        if (!m_display)
            return;
        @autoreleasepool {
            m_display = nil; // macOS removes it
        }
        m_points = QSize();
        // Whatever was moved or mirrored for it.
        CGRestorePermanentDisplayConfiguration();
    }

private:
    bool create()
    {
        CGVirtualDisplayDescriptor *descriptor = [[NSClassFromString(@"CGVirtualDisplayDescriptor") alloc] init];
        descriptor.name = @"Floofy";
        descriptor.maxPixelsWide = uint32_t(kLargest.width());
        descriptor.maxPixelsHigh = uint32_t(kLargest.height());
        descriptor.sizeInMillimeters = CGSizeMake(600, 337);
        // Always the same one, as macOS keeps settings for every display it has ever seen.
        descriptor.vendorID = 0x464c;
        descriptor.productID = 0x4659;
        descriptor.serialNum = 1;
        descriptor.redPrimary = CGPointMake(0.640, 0.330); // sRGB
        descriptor.greenPrimary = CGPointMake(0.300, 0.600);
        descriptor.bluePrimary = CGPointMake(0.150, 0.060);
        descriptor.whitePoint = CGPointMake(0.3127, 0.3290);
        descriptor.queue = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
        const auto terminated = std::make_shared<std::atomic<bool>>(false);
        descriptor.terminationHandler = ^(id, id) { *terminated = true; };
        m_terminated = terminated;
        m_display = [[NSClassFromString(@"CGVirtualDisplay") alloc] initWithDescriptor:descriptor];
        if (!m_display)
            qWarning() << "macOS made no virtual display";
        return m_display != nil;
    }

    // The mode with exactly that size, once macOS has it.
    CfPtr<CGDisplayModeRef> findMode() const
    {
        const CGDirectDisplayID id = m_display.displayID;
        const QSize pixels = m_retina ? m_points * 2 : m_points;
        NSDictionary *all = @{ (__bridge NSString *) kCGDisplayShowDuplicateLowResolutionModes: @YES };
        const CfPtr<CFArrayRef> modes(CGDisplayCopyAllDisplayModes(id, (__bridge CFDictionaryRef) all));
        for (CFIndex i = 0; modes && i < CFArrayGetCount(modes.get()); ++i) {
            const auto mode = CGDisplayModeRef(const_cast<void *>(CFArrayGetValueAtIndex(modes.get(), i)));
            if (QSize(int(CGDisplayModeGetWidth(mode)), int(CGDisplayModeGetHeight(mode))) == m_points
                && QSize(int(CGDisplayModeGetPixelWidth(mode)), int(CGDisplayModeGetPixelHeight(mode))) == pixels)
                return CfPtr<CGDisplayModeRef>::shared(mode);
        }
        return {};
    }

    std::vector<CGDirectDisplayID> others() const
    {
        std::vector<CGDirectDisplayID> ids = onlineDisplays();
        ids.erase(std::remove(ids.begin(), ids.end(), m_display.displayID), ids.end());
        return ids;
    }

    bool isArranged() const
    {
        const CGDirectDisplayID id = m_display.displayID;
        const CfPtr<CGDisplayModeRef> mode(CGDisplayCopyDisplayMode(id));
        if (CGMainDisplayID() != id || !mode || !CGSizeEqualToSize(CGDisplayBounds(id).size, CGSizeMake(m_points.width(), m_points.height()))
            || int(CGDisplayModeGetPixelWidth(mode.get())) != m_points.width() * (m_retina ? 2 : 1))
            return false;
        const std::vector<CGDirectDisplayID> ids = others();
        return std::all_of(ids.begin(), ids.end(), [&](CGDirectDisplayID other) {
            return (CGDisplayMirrorsDisplay(other) == id) == (m_mode == ViewMode::FitAlone);
        });
    }

    // Makes it the main display. The others show the same as this one, or stand to its right. macOS has
    // no way to turn one off.
    bool arrange()
    {
        CfPtr<CGDisplayModeRef> mode;
        if (!waitUntil(kArrivalMs, [&] { return *m_terminated || bool(mode = findMode()); }) || !mode) {
            qWarning() << "The virtual display did not get the size" << m_points << "retina" << m_retina;
            return false;
        }
        const CGDirectDisplayID id = m_display.displayID;
        const std::vector<CGDirectDisplayID> ids = others();
        CGRect around = CGRectNull;
        for (const CGDirectDisplayID other : ids) {
            if (CGDisplayMirrorsDisplay(other) == kCGNullDirectDisplay)
                around = CGRectUnion(around, CGDisplayBounds(other));
        }

        CGDisplayConfigRef change = nullptr;
        if (CGBeginDisplayConfiguration(&change) != kCGErrorSuccess)
            return false;
        CGConfigureDisplayWithDisplayMode(change, id, mode.get(), nullptr);
        CGConfigureDisplayOrigin(change, id, 0, 0);
        for (const CGDirectDisplayID other : ids) {
            if (m_mode == ViewMode::FitAlone) {
                CGConfigureDisplayMirrorOfDisplay(change, other, id);
            } else if (CGDisplayMirrorsDisplay(other) == id) {
                CGConfigureDisplayMirrorOfDisplay(change, other, kCGNullDirectDisplay);
                CGConfigureDisplayOrigin(change, other, m_points.width(), 0);
            } else if (CGDisplayMirrorsDisplay(other) == kCGNullDirectDisplay) {
                const CGRect bounds = CGDisplayBounds(other);
                CGConfigureDisplayOrigin(change, other, int32_t(m_points.width() + bounds.origin.x - around.origin.x),
                                         int32_t(bounds.origin.y - around.origin.y));
            }
        }
        // Only for as long as this process runs, however it ends.
        const CGError error = CGCompleteDisplayConfiguration(change, kCGConfigureForAppOnly);
        if (error != kCGErrorSuccess) {
            qWarning() << "macOS did not arrange the displays:" << error;
            return false;
        }
        const bool arranged = waitUntil(kArrivalMs, [this] { return isArranged(); });
        if (!arranged)
            qWarning() << "The displays did not stay as arranged";
        return arranged;
    }

    CGVirtualDisplay *m_display = nil;
    std::shared_ptr<std::atomic<bool>> m_terminated = std::make_shared<std::atomic<bool>>(false); // macOS took it away
    QSize m_points;
    bool m_retina = false;
    quint8 m_mode = ViewMode::FitAlone;
};

} // namespace

bool VirtualDisplay::isInstalled()
{
    return NSClassFromString(@"CGVirtualDisplay") && NSClassFromString(@"CGVirtualDisplayDescriptor")
        && NSClassFromString(@"CGVirtualDisplaySettings") && NSClassFromString(@"CGVirtualDisplayMode");
}

void VirtualDisplay::run()
{
    Display display;
    std::optional<ViewRequest> wanted;
    int attempts = 0; // left to show it
    // While the lock screen is up, macOS puts off adding and removing a display. Doing that later can
    // leave it unable to capture any, until it is restarted. So everything stays as it is until then.
    std::optional<Clock::time_point> locked; // when it was last seen
    bool postponed = false;                  // there is something to do afterwards
    for (;;) {
        bool changed = false;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            const auto awaited = [this] { return m_stop || m_changed || (m_hideAt && Clock::now() >= *m_hideAt); };
            // Without a display and without a plan there is nothing to do.
            if (attempts > 0) {
                // at once
            } else if (display.isShown() || postponed || m_hideAt) {
                Clock::time_point until = Clock::now() + std::chrono::milliseconds(kLookMs);
                if (m_hideAt)
                    until = std::min(until, *m_hideAt);
                m_wake.wait_until(lock, until, awaited);
            } else {
                m_wake.wait(lock, [this] { return m_stop || m_changed || m_hideAt; });
            }
            if (m_stop)
                return;
            if (m_hideAt && Clock::now() >= *m_hideAt) {
                m_wanted.reset();
                m_hideAt.reset();
                m_changed = true;
            }
            changed = m_changed;
            m_changed = false;
            wanted = m_wanted;
        }

        @autoreleasepool {
            if (LockScreen::isUp())
                locked = Clock::now();
            if (locked && Clock::now() - *locked < std::chrono::milliseconds(kUnlockedMs)) {
                postponed = postponed || changed || attempts > 0;
                attempts = 0;
                if (changed)
                    emit statusChanged(!isInstalled() ? DisplayStatus::NotInstalled : display.isShown() ? DisplayStatus::On : DisplayStatus::Off);
                continue;
            }
            changed = changed || postponed;
            postponed = false;

            if (changed && !wanted) {
                attempts = 0;
                display.hide();
                emit statusChanged(isInstalled() ? DisplayStatus::Off : DisplayStatus::NotInstalled);
            } else if (changed && !isInstalled()) {
                attempts = 0;
                emit statusChanged(DisplayStatus::NotInstalled);
            } else if (changed) {
                attempts = kAttempts;
            }
            if (attempts > 0) {
                if (display.show(*wanted)) {
                    attempts = 0;
                    emit statusChanged(DisplayStatus::On);
                } else if (--attempts == 0) {
                    display.hide();
                    emit statusChanged(DisplayStatus::Failed);
                } else {
                    display.hide(); // and start afresh
                }
            } else if (display.isShown() && !display.keep()) {
                display.hide();
                attempts = kAttempts;
            }
        }
    }
}
