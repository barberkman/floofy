// Manual check, not part of ctest because it changes this PC's displays for about a minute and needs
// the virtual display's driver: turn that on in Floofy's settings first, or run
// "FloofyService.exe --install-display" as administrator. Shows the virtual display in several sizes
// and says how long each change took, and whether everything is back afterwards, also after a crash.
//
//   cmake --build --preset debug --target check_display
//   build\Debug\check_display.exe        (Qt's bin folder on PATH)

#include "platform/win/ScreenCapture.h"
#include "platform/win/Screens.h"
#include "platform/win/VirtualDisplay.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QProcess>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <functional>
#include <thread>

#include <cstdio>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellscalingapi.h>

using floofy::ViewRequest;
namespace ViewMode = floofy::ViewMode;
namespace DisplayStatus = floofy::DisplayStatus;

namespace {

constexpr int kTimeoutMs = 30000;
constexpr int kTooSlowMs = 2000;
int s_failures = 0;
bool s_captures = false; // this PC can capture its own monitor at all

void report(bool ok, const QString &what)
{
    s_failures += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", qPrintable(what));
    std::fflush(stdout);
}

QString describe(const QList<QRect> &monitors)
{
    QStringList list;
    for (const QRect &monitor : monitors)
        list.append(QString("%1x%2 at %3,%4").arg(monitor.width()).arg(monitor.height()).arg(monitor.x()).arg(monitor.y()));
    return list.isEmpty() ? "none" : list.join("; ");
}

QList<QRect> sorted(QList<QRect> monitors)
{
    std::sort(monitors.begin(), monitors.end(), [](const QRect &a, const QRect &b) {
        return a.x() != b.x() ? a.x() < b.x() : a.y() < b.y();
    });
    return monitors;
}

// The main display, which is where a slave's picture comes from.
QRect mainMonitor()
{
    const QList<QRect> monitors = Screens::monitors();
    for (const QRect &monitor : monitors) {
        if (monitor.topLeft() == QPoint(0, 0))
            return monitor;
    }
    return QRect();
}

int mainScale()
{
    UINT x = 0, y = 0;
    GetDpiForMonitor(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), MDT_EFFECTIVE_DPI, &x, &y);
    return int(x * 100 / 96);
}

// The next status, or Unknown when there is none in time.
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

bool waitForMonitors(const QList<QRect> &expected, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (sorted(Screens::monitors()) != expected) {
        if (timer.elapsed() > timeoutMs)
            return false;
        QThread::msleep(100);
    }
    return true;
}

// Whether Floofy can take a picture of the main display.
bool canCapture(const QSize &size)
{
    bool ok = false;
    std::thread([&] { // see InputDesktop: not on a thread with an event loop
        ScreenCapture capture;
        QElapsedTimer timer;
        timer.start();
        while (!ok && timer.elapsed() < 3000) {
            SetCursorPos(100 + int(timer.elapsed()) % 50, 100); // so that something changes
            capture.next(100);
            ok = capture.picture() && capture.screen().size() == size;
        }
    }).join();
    return ok;
}

// False when it could not be shown at all.
bool show(VirtualDisplay &display, const ViewRequest &view, int others)
{
    qint64 took = 0;
    const QString name = QString("%1x%2 at %3 Hz and %4 %, others %5").arg(view.width).arg(view.height).arg(view.refresh)
                             .arg(view.scale).arg(view.mode == ViewMode::FitAlone ? "off" : "on");
    const quint8 status = change(display, [&] { display.show(view); }, &took);
    report(status == DisplayStatus::On, QString("%1: %2 ms").arg(name).arg(took));
    if (status != DisplayStatus::On)
        return false;
    if (took > kTooSlowMs)
        std::printf("      slower than %d ms\n", kTooSlowMs);
    const QSize size(view.width, view.height);
    report(mainMonitor().size() == size, QString("  the displays: %1").arg(describe(Screens::monitors())));
    if (view.mode == ViewMode::FitAlone)
        report(Screens::monitors().size() == 1, "  the others are off");
    else
        report(Screens::monitors().size() == others + 1, "  the others are on");
    report(mainScale() == view.scale, QString("  the scale is %1 %").arg(mainScale()));
    if (s_captures)
        report(canCapture(size), "  it can be captured");
    return true;
}

} // namespace

int main(int argc, char *argv[])
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    qputenv("QT_FORCE_STDERR_LOGGING", "1"); // what VirtualDisplay has to say
    qSetMessagePattern("      [%{time process} s] %{message}");
    QCoreApplication app(argc, argv);

    if (app.arguments().value(1) == "crash") { // started by the last step below
        VirtualDisplay display;
        const bool ok = change(display, [&] { display.show({ ViewMode::FitAlone, 1500, 900, 100, 60 }); }) == DisplayStatus::On;
        std::printf("%s\n", ok ? "shown" : "failed");
        std::fflush(stdout);
        TerminateProcess(GetCurrentProcess(), 0);
    }

    const QList<QRect> before = sorted(Screens::monitors());
    const int others = int(before.size());
    std::printf("      the displays before: %s\n", qPrintable(describe(before)));
    if (!VirtualDisplay::isInstalled()) {
        report(false, "the driver is installed and running");
        return 1;
    }
    s_captures = canCapture(mainMonitor().size());
    std::printf("      %s\n", s_captures ? "this PC can be captured" : "NOT CHECKED: whether it can be captured, as not even this PC's own monitor can");
    {
        VirtualDisplay display;
        if (!show(display, { ViewMode::FitBeside, 1320, 1062, 100, 60 }, others))
            return 1; // the rest would only take long
        show(display, { ViewMode::FitBeside, 1458, 1062, 100, 60 }, others); // the sidebar was collapsed
        show(display, { ViewMode::FitBeside, 1458, 1062, 150, 60 }, others);
        show(display, { ViewMode::FitAlone, 1458, 1062, 100, 60 }, others);
        show(display, { ViewMode::FitAlone, 2560, 1440, 100, 144 }, others);
        show(display, { ViewMode::FitAlone, 3840, 2160, 200, 60 }, others);
        show(display, { ViewMode::FitAlone, 814, 1002, 100, 60 }, others);
        show(display, { ViewMode::FitBeside, 1320, 1062, 125, 60 }, others);

        qint64 took = 0;
        const quint8 status = change(display, [&] { display.hide(0); }, &took);
        report(status == DisplayStatus::Off, QString("hidden: %1 ms").arg(took));
        report(waitForMonitors(before, 5000), QString("  the displays are back: %1").arg(describe(Screens::monitors())));
    }

    QProcess crash;
    crash.start(QCoreApplication::applicationFilePath(), { "crash" });
    crash.waitForFinished(kTimeoutMs);
    report(crash.readAllStandardOutput().trimmed() == "shown", "shown by a process that then crashed");
    QElapsedTimer timer;
    timer.start();
    const bool back = waitForMonitors(before, 10000);
    report(back, QString("  the displays are back %1 ms later: %2").arg(timer.elapsed()).arg(describe(Screens::monitors())));

    std::printf(s_failures ? "\n%d of the checks failed\n" : "\nall is well\n", s_failures);
    return s_failures ? 1 : 0;
}
