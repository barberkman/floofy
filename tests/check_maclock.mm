// Manual check, not part of ctest because it locks this Mac twice. Is the lock screen captured, also when
// its display was asleep, can the password be typed there, and does the virtual display wait until it is
// gone?
//
//   cmake --build --preset mac-debug --target check_maclock
//   build/Debug/check_maclock [folder for the pictures]
// It needs the permissions "Screen Recording" and "Accessibility" for the program it is started from.
// With FLOOFY_CHECK_PASSWORD, small letters and digits only, it unlocks the Mac itself. Otherwise unlock
// it when told to. FLOOFY_CHECK_SECONDS is how long it stays locked the first time, 10 if not given: the
// lock screen switches the display off after a minute if nobody looks.

#include "core/Protocol.h"
#include "platform/InputInjector.h"
#include "platform/Screens.h"
#include "platform/VirtualDisplay.h"
#include "platform/mac/CfPtr.h"
#include "platform/mac/KeyCodes.h"
#include "platform/mac/LockScreen.h"
#include "platform/mac/ScreenCapture.h"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>

#import <AppKit/AppKit.h>
#import <VideoToolbox/VideoToolbox.h>
#import <Vision/Vision.h>

#include <algorithm>
#include <cstdio>
#include <dlfcn.h>
#include <functional>

namespace ViewMode = floofy::ViewMode;
namespace DisplayStatus = floofy::DisplayStatus;
using Result = ScreenCapture::Result;

namespace {

constexpr QSize kView(1500, 900);
int s_failures = 0;
QDir s_folder;

void report(bool ok, const QString &what)
{
    s_failures += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", qPrintable(what));
    std::fflush(stdout);
}

bool waitUntil(int timeoutMs, const std::function<bool()> &condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > timeoutMs)
            return false;
        QEventLoop loop;
        QTimer::singleShot(50, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return true;
}

void wait(int ms)
{
    waitUntil(ms, [] { return false; });
}

// What a user could read there.
QString textOf(CGImageRef image)
{
    VNRecognizeTextRequest *request = [[VNRecognizeTextRequest alloc] init];
    [[[VNImageRequestHandler alloc] initWithCGImage:image options:@{}] performRequests:@[ request ] error:nil];
    QStringList lines;
    for (VNRecognizedTextObservation *line in request.results)
        lines.append(QString::fromNSString([line topCandidates:1].firstObject.string));
    return lines.join(" | ");
}

// Nothing is captured if this is the same everywhere.
int contrast(CVPixelBufferRef picture)
{
    CVPixelBufferLockBaseAddress(picture, kCVPixelBufferLock_ReadOnly);
    const auto *y = static_cast<const uchar *>(CVPixelBufferGetBaseAddressOfPlane(picture, 0));
    int darkest = 255, brightest = 0;
    for (size_t row = 0; row < CVPixelBufferGetHeight(picture); row += 4) {
        for (size_t x = 0; x < CVPixelBufferGetWidth(picture); x += 4) {
            const int value = y[row * CVPixelBufferGetBytesPerRowOfPlane(picture, 0) + x];
            darkest = std::min(darkest, value);
            brightest = std::max(brightest, value);
        }
    }
    CVPixelBufferUnlockBaseAddress(picture, kCVPixelBufferLock_ReadOnly);
    return brightest - darkest;
}

int end()
{
    std::printf(s_failures ? "\n%d of the checks failed\n" : "\nall is well\n", s_failures);
    return s_failures ? 1 : 0;
}

// Captures for that long, as the ScreenStreamer does, and keeps the last picture as a file. Returns the
// text in it.
QString look(ScreenCapture &capture, int ms, const QString &name, const QString &what)
{
    int pictures = 0, problems = 0;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        const Result result = capture.next(100);
        pictures += result == Result::Picture;
        if (result != Result::Picture && result != Result::Unchanged) {
            ++problems;
            wait(250);
        }
        QCoreApplication::processEvents();
    }
    const CVPixelBufferRef picture = capture.picture();
    const int seen = picture ? contrast(picture) : 0;
    report(seen > 20, QString("%1: %2 pictures in %3 s, the last with a contrast of %4, and %5 times none")
                          .arg(what).arg(pictures).arg(ms / 1000).arg(seen).arg(problems));
    if (!picture)
        return QString();
    CfPtr<CGImageRef> image;
    VTCreateCGImageFromCVPixelBuffer(picture, nullptr, image.out());
    NSBitmapImageRep *bitmap = [[NSBitmapImageRep alloc] initWithCGImage:image.get()];
    [[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:s_folder.filePath(name + ".png").toNSString() atomically:YES];
    const QString text = textOf(image.get());
    std::printf("      it reads: %s\n", qPrintable(text));
    std::fflush(stdout);
    return text;
}

bool lock()
{
    // What the entry in the Apple menu does. It is not in any header.
    void *library = dlopen("/System/Library/PrivateFrameworks/login.framework/Versions/Current/login", RTLD_LAZY);
    const auto lockScreen = library ? reinterpret_cast<int (*)()>(dlsym(library, "SACLockScreenImmediate")) : nullptr;
    if (!lockScreen)
        return false;
    lockScreen();
    const bool up = waitUntil(10000, [] { return LockScreen::isUp(); });
    wait(2000); // it slides in
    return up;
}

// As it comes from a master: with the codes of Windows.
void press(InputInjector &injector, char letter)
{
    for (quint16 code = 0; code < 128; ++code) {
        const std::optional<KeyCodes::WindowsKey> key = KeyCodes::toWindows(code);
        if (!key || key->extended || key->vk != (letter == '\r' ? 0x0D : QChar(letter).toUpper().unicode()))
            continue;
        injector.key(key->scan, key->vk, true, false);
        wait(30);
        injector.key(key->scan, key->vk, false, false);
        wait(70);
        return;
    }
}

bool unlock(ScreenCapture &capture, const QString &picture)
{
    const QByteArray password = qgetenv("FLOOFY_CHECK_PASSWORD");
    if (password.isEmpty()) {
        std::printf("      unlock this Mac now\n");
        std::fflush(stdout);
        return waitUntil(120000, [] { return !LockScreen::isUp(); });
    }
    InputInjector injector;
    const QRect screen = Screens::monitors().value(0);
    injector.enter(screen.width() / 2, screen.height() / 2);
    injector.button(floofy::Button::Left, true, screen.width() / 2, screen.height() / 2);
    injector.button(floofy::Button::Left, false, screen.width() / 2, screen.height() / 2);
    wait(1500); // the password field comes
    const QString empty = look(capture, 1000, picture + "-field", "the password field");
    for (const char letter : password)
        press(injector, letter);
    const QString typed = look(capture, 1000, picture, "with the password typed");
    static const QRegularExpression dots("[\u2022\u25CF.]{4}");
    report(!empty.contains(dots) && typed.contains(dots), "  the field was empty, and has dots now");
    press(injector, '\r');
    injector.leave();
    if (waitUntil(15000, [] { return !LockScreen::isUp(); }))
        return true;
    look(capture, 1000, picture + "-refused", "still locked");
    return false;
}

QString describe()
{
    QStringList list;
    for (const QRect &r : Screens::monitors())
        list.append(QString("%1x%2 at %3,%4").arg(r.width()).arg(r.height()).arg(r.x()).arg(r.y()));
    return list.join("; ");
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    s_folder.setPath(app.arguments().value(1, "."));
    s_folder.mkpath(".");
    const int seconds = qEnvironmentVariableIntValue("FLOOFY_CHECK_SECONDS") > 0 ? qEnvironmentVariableIntValue("FLOOFY_CHECK_SECONDS") : 10;

    const QString before = describe();
    std::printf("      the displays before: %s\n", qPrintable(before));
    VirtualDisplay display;
    int status = -1;
    QObject::connect(&display, &VirtualDisplay::statusChanged, &app, [&](quint8 now) {
        status = now;
        std::printf("      the virtual display now has the status %d\n", now);
    });

    ScreenCapture running;
    look(running, 2000, "1-desktop", "the desktop");

    report(lock(), "locked");
    look(running, 3000, "2-lock-screen", "the lock screen, with a stream from before");
    ScreenCapture fresh;
    const QString lockScreen = look(fresh, seconds * 1000, "3-lock-screen-new-stream", "the lock screen, with a new stream");
    report(!CGDisplayIsAsleep(CGMainDisplayID()), "  the display is on");

    QProcess::execute("/usr/bin/pmset", { "displaysleepnow" });
    if (waitUntil(5000, [] { return CGDisplayIsAsleep(CGMainDisplayID()); })) {
        ScreenCapture waking;
        look(waking, 10000, "3-lock-screen-woken", "the lock screen, after the display was asleep");
    } else {
        std::printf("      the display does not go to sleep\n");
    }

    display.show({ ViewMode::FitAlone, kView.width(), kView.height(), 100, 60 });
    wait(4000);
    report(status == DisplayStatus::Off && describe() == before, "the virtual display waits: " + describe());

    const bool unlocked = unlock(fresh, "4-password");
    report(unlocked, "unlocked");
    if (!unlocked)
        return end(); // the rest would only fail as well
    QElapsedTimer sinceUnlocked;
    sinceUnlocked.start();
    report(look(fresh, 1500, "5-desktop", "the desktop, with the stream from the lock screen") != lockScreen, "  the lock screen is gone");
    report(describe() == before, "  the virtual display still waits: " + describe());
    report(waitUntil(15000, [&] { return status == DisplayStatus::On; }) && Screens::monitors().value(0) == QRect(QPoint(), kView),
           QString("  it came %1 ms after that: ").arg(sinceUnlocked.elapsed()) + describe());
    look(fresh, 2000, "6-virtual-display", "the virtual display");

    const QString with = describe();
    report(lock(), "locked again");
    look(fresh, 3000, "7-lock-screen-virtual-display", "the lock screen on the virtual display");
    display.hide(0);
    wait(4000);
    report(status == DisplayStatus::On && describe() == with, "the virtual display stays: " + describe());
    report(unlock(fresh, "8-password"), "unlocked");
    report(waitUntil(15000, [&] { return status == DisplayStatus::Off && describe() == before; }), "  and then goes: " + describe());
    look(fresh, 3000, "9-desktop", "the desktop");
    return end();
}
