// Manual check, not part of ctest because it moves the real mouse cursor for a moment:
// does InputInjector put the cursor on exactly the pixel it is told to?
//
//   cmake --build --preset debug --target check_injector
//   build\Debug\check_injector.exe        (Qt's bin folder on PATH)

#include "platform/win/InputInjector.h"
#include "platform/win/Screens.h"

#include <QGuiApplication>

#include <cstdio>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv); // makes the process DPI-aware, like the real app

    POINT original = {};
    if (!GetCursorPos(&original)) {
        std::printf("The desktop is locked or not interactive; run this again after unlocking.\n");
        return 2;
    }

    const QRect desktop = Screens::desktop();
    const QList<QRect> monitors = Screens::monitors();
    std::printf("desktop %dx%d at (%d,%d), %d monitor(s)\n", desktop.width(), desktop.height(),
                desktop.x(), desktop.y(), int(monitors.size()));

    InputInjector injector;
    int failures = 0;
    for (const QRect &monitor : monitors) {
        // Corners and a few points inside each monitor, as positions on the whole desktop.
        const QRect m = monitor.translated(-desktop.topLeft());
        const QPoint points[] = { m.topLeft(), m.bottomRight(), m.center(),
                                  m.topLeft() + QPoint(123, 457), QPoint(m.right() - 1, m.top() + 1) };
        for (const QPoint &target : points) {
            injector.move(target.x(), target.y());
            Sleep(30);
            POINT now = {};
            GetCursorPos(&now);
            const QPoint got(now.x - desktop.x(), now.y - desktop.y());
            const bool ok = got == target;
            failures += !ok;
            std::printf("%s  asked (%d,%d)  got (%d,%d)\n", ok ? "ok  " : "FAIL", target.x(), target.y(), got.x(), got.y());
        }
    }

    SetCursorPos(original.x, original.y);
    std::printf("%d failure(s)\n", failures);
    return failures;
}
