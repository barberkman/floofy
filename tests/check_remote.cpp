// Manual check, not part of ctest because it needs a screen: a slave for trying remote desktop with
// master and slave on one PC. It shows this PC's screen, but only prints the input it gets.
// Applied for real, the cursor would chase itself through the picture of its own screen.
//
//   cmake --build --preset debug --target check_remote
//   build\Debug\check_remote.exe <port> <key>        (Qt's bin folder on PATH)

#include "net/SlaveSession.h"
#include "platform/win/ScreenShare.h"
#include "platform/win/Screens.h"

#include <QCoreApplication>

#include <cstdio>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using floofy::SlaveSession;

int main(int argc, char **argv)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        std::printf("check_remote <port> <key>\n");
        return 1;
    }
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    SlaveSession session;
    ScreenShare share(&session);
    int moves = 0;
    const auto print = [&moves](const QString &text) {
        if (moves > 0)
            std::printf("  %d move(s)\n", moves);
        moves = 0;
        std::printf("%s\n", qPrintable(text));
    };
    QObject::connect(&session, &SlaveSession::listeningChanged, [&](bool listening, const QString &error) {
        print(listening ? "listening" : "cannot listen: " + error);
    });
    QObject::connect(&session, &SlaveSession::masterChanged, [&](bool connected) { print(connected ? "master connected" : "master gone"); });
    QObject::connect(&share, &ScreenShare::viewingChanged, &app, [&](bool viewing) { print(viewing ? "viewing" : "not viewing"); });
    QObject::connect(&session, &SlaveSession::enter, [&](int x, int y) { print(QString("enter %1,%2").arg(x).arg(y)); });
    QObject::connect(&session, &SlaveSession::move, [&](int, int) { ++moves; });
    QObject::connect(&session, &SlaveSession::button, [&](int button, bool down, int x, int y) {
        print(QString("button %1 %2 at %3,%4").arg(button).arg(down ? "down" : "up").arg(x).arg(y));
    });
    QObject::connect(&session, &SlaveSession::wheel, [&](int delta, bool horizontal, int x, int y) {
        print(QString("wheel %1%2 at %3,%4").arg(delta).arg(horizontal ? " horizontal" : "").arg(x).arg(y));
    });
    QObject::connect(&session, &SlaveSession::key, [&](int scan, int vk, bool down, bool) {
        print(QString("key vk %1 scan %2 %3").arg(vk, 0, 16).arg(scan, 0, 16).arg(down ? "down" : "up"));
    });
    QObject::connect(&session, &SlaveSession::leave, [&] { print("leave"); });

    session.listen(quint16(std::atoi(argv[1])), floofy::deriveKey(QString::fromLocal8Bit(argv[2])), Screens::desktop().size(), 0);
    return app.exec();
}
