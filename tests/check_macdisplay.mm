// Manual check, not part of ctest because it changes this Mac's displays for about half a minute. Shows
// the virtual display in several sizes and says how long each change took, and whether everything is
// back afterwards, also after a crash. And whether it leaves them alone while the lock screen is up, which
// is only pretended here; check_maclock has a real one.
//
//   cmake --build --preset mac-debug --target check_macdisplay
//   build/Debug/check_macdisplay [monitor]
// "monitor" adds another virtual display first, which stands in for a real one on a Mac without.

#include "platform/Screens.h"
#include "platform/VirtualDisplay.h"
#include "platform/mac/CfPtr.h"
#include "platform/mac/Displays.h"
#include "platform/mac/LockScreen.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QProcess>
#include <QTimer>

#import <AppKit/AppKit.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <functional>

using floofy::ViewRequest;
namespace ViewMode = floofy::ViewMode;
namespace DisplayStatus = floofy::DisplayStatus;

namespace {

constexpr int kTimeoutMs = 20000;
int s_failures = 0;
std::atomic<bool> s_locked{ false };

void report(bool ok, const QString &what)
{
    s_failures += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", qPrintable(what));
    std::fflush(stdout);
}

void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

bool waitUntil(int timeoutMs, const std::function<bool()> &condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > timeoutMs)
            return false;
        wait(50);
    }
    return true;
}

// Every display with its place and size, and whether it shows the same as another one. Without their
// numbers, which change.
QString describe()
{
    CGDirectDisplayID ids[16];
    uint32_t count = 0;
    CGGetOnlineDisplayList(16, ids, &count);
    QStringList list;
    for (uint32_t i = 0; i < count; ++i) {
        const CGRect r = CGDisplayBounds(ids[i]);
        const CfPtr<CGDisplayModeRef> mode(CGDisplayCopyDisplayMode(ids[i]));
        list.append(QString("%1x%2 at %3,%4%5%6").arg(r.size.width).arg(r.size.height).arg(r.origin.x).arg(r.origin.y)
                        .arg(mode && CGDisplayModeGetPixelWidth(mode.get()) > CGDisplayModeGetWidth(mode.get()) ? " retina" : "")
                        .arg(CGDisplayMirrorsDisplay(ids[i]) != kCGNullDirectDisplay ? " mirrors" : ""));
    }
    std::sort(list.begin(), list.end());
    return list.join("; ");
}

quint8 change(VirtualDisplay &display, const std::function<void()> &start, qint64 *took = nullptr)
{
    quint8 status = DisplayStatus::Unknown;
    QEventLoop loop;
    QObject::connect(&display, &VirtualDisplay::statusChanged, &loop, [&](quint8 now) {
        status = now;
        loop.quit();
    });
    QTimer::singleShot(kTimeoutMs, &loop, &QEventLoop::quit);
    QElapsedTimer timer;
    timer.start();
    start();
    loop.exec();
    if (took)
        *took = timer.elapsed();
    return status;
}

void show(VirtualDisplay &display, const ViewRequest &view, int monitors)
{
    qint64 took = 0;
    const quint8 status = change(display, [&] { display.show(view); }, &took);
    const bool alone = view.mode == ViewMode::FitAlone;
    report(status == DisplayStatus::On, QString("%1x%2 at %3 %, others %4: %5 ms").arg(view.width).arg(view.height)
                                            .arg(view.scale).arg(alone ? "mirror it" : "beside it").arg(took));
    const QList<QRect> screens = Screens::monitors();
    const QRect main = screens.value(0);
    report(main == QRect(0, 0, view.width, view.height), "  the displays: " + describe());
    report(screens.size() == (alone ? 1 : monitors + 1), QString("  %1 of them for windows").arg(screens.size()));
    report(Displays::state().scale == (view.scale >= 150 ? 2 : 1), QString("  the scale is %1").arg(Displays::state().scale));
}

} // namespace

// In place of the real one, which the linker then leaves out of this program.
bool LockScreen::isUp()
{
    return s_locked;
}

@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(uint32_t)width height:(uint32_t)height refreshRate:(double)refreshRate;
@end
@interface CGVirtualDisplaySettings : NSObject
@property (nonatomic, copy) NSArray *modes;
@end
@interface CGVirtualDisplayDescriptor : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic) uint32_t maxPixelsWide, maxPixelsHigh, vendorID, productID, serialNum;
@property (nonatomic) CGSize sizeInMillimeters;
@end
@interface CGVirtualDisplay : NSObject
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor *)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings *)settings;
@end

static CGVirtualDisplay *addMonitor()
{
    CGVirtualDisplayDescriptor *descriptor = [[NSClassFromString(@"CGVirtualDisplayDescriptor") alloc] init];
    descriptor.name = @"Stand-in monitor";
    descriptor.maxPixelsWide = 1440;
    descriptor.maxPixelsHigh = 900;
    descriptor.vendorID = 0x464c;
    descriptor.productID = 0x4d4f;
    descriptor.serialNum = 7;
    descriptor.sizeInMillimeters = CGSizeMake(330, 206);
    CGVirtualDisplay *display = [[NSClassFromString(@"CGVirtualDisplay") alloc] initWithDescriptor:descriptor];
    CGVirtualDisplaySettings *settings = [[NSClassFromString(@"CGVirtualDisplaySettings") alloc] init];
    settings.modes = @[ [[NSClassFromString(@"CGVirtualDisplayMode") alloc] initWithWidth:1440 height:900 refreshRate:60] ];
    [display applySettings:settings];
    return display;
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv); // tells this process about changed displays
    if (app.arguments().value(1) == "crash") { // started by the last step below
        VirtualDisplay display;
        const bool ok = change(display, [&] { display.show({ ViewMode::FitAlone, 1500, 900, 100, 60 }); }) == DisplayStatus::On;
        std::printf("%s\n", ok ? "shown" : "failed");
        std::fflush(stdout);
        raise(SIGKILL);
    }

    CGVirtualDisplay *monitor = app.arguments().value(1) == "monitor" ? addMonitor() : nil;
    wait(1500);
    const QString before = describe();
    const int monitors = int(Screens::monitors().size());
    std::printf("      the displays before: %s\n", qPrintable(before));
    if (!VirtualDisplay::isInstalled()) {
        report(false, "this macOS has virtual displays");
        return 1;
    }
    {
        VirtualDisplay display;
        // Without any monitor, macOS has a display of its own, which goes when there is another one.
        change(display, [&] { display.show({ ViewMode::FitBeside, 1000, 700, 100, 60 }); });
        const int others = Screens::monitors().size() == 1 && monitors == 1 && !monitor ? 0 : monitors;
        if (others == 0)
            std::printf("      this Mac has no monitor\n");
        show(display, { ViewMode::FitBeside, 1320, 1062, 100, 60 }, others);
        show(display, { ViewMode::FitBeside, 1458, 1062, 100, 60 }, others); // the sidebar was collapsed
        show(display, { ViewMode::FitAlone, 1458, 1062, 100, 60 }, others);
        show(display, { ViewMode::FitAlone, 2916, 2124, 200, 120 }, others);
        show(display, { ViewMode::FitBeside, 2916, 2124, 200, 60 }, others);
        show(display, { ViewMode::FitAlone, 3840, 2160, 150, 60 }, others);
        show(display, { ViewMode::FitAlone, 814, 1002, 100, 60 }, others);

        qint64 took = 0;
        const quint8 status = change(display, [&] { display.hide(0); }, &took);
        report(status == DisplayStatus::Off, QString("hidden: %1 ms").arg(took));
        report(waitUntil(5000, [&] { return describe() == before; }), "  the displays are back: " + describe());
        wait(1500);
        report(describe() == before, "  and stay: " + describe());

        s_locked = true;
        const ViewRequest view{ ViewMode::FitAlone, 1500, 900, 100, 60 };
        report(change(display, [&] { display.show(view); }) == DisplayStatus::Off, "locked: it is not shown");
        wait(4000);
        report(describe() == before, "  the displays are as before: " + describe());
        report(change(display, [&] { s_locked = false; }, &took) == DisplayStatus::On && took >= 2000, QString("unlocked: shown after %1 ms").arg(took));
        const QString with = describe();
        s_locked = true;
        wait(1500);
        report(change(display, [&] { display.hide(0); }) == DisplayStatus::On, "locked: it is not hidden");
        wait(4000);
        report(describe() == with, "  the displays are as before: " + describe());
        report(change(display, [&] { s_locked = false; }, &took) == DisplayStatus::Off && took >= 2000, QString("unlocked: hidden after %1 ms").arg(took));
        report(waitUntil(5000, [&] { return describe() == before; }), "  the displays are back: " + describe());

        show(display, view, others); // and is gone with the object
    }
    report(waitUntil(5000, [&] { return describe() == before; }), "  the displays are back: " + describe());

    QProcess crash;
    crash.start(QCoreApplication::applicationFilePath(), { "crash" });
    QEventLoop loop;
    QObject::connect(&crash, &QProcess::finished, &loop, &QEventLoop::quit);
    loop.exec();
    report(crash.readAllStandardOutput().trimmed() == "shown", "shown by a process that was then killed");
    report(waitUntil(10000, [&] { return describe() == before; }), "  the displays are back: " + describe());

    std::printf(s_failures ? "\n%d of the checks failed\n" : "\nall is well\n", s_failures);
    return s_failures ? 1 : 0;
}
