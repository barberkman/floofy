// FloofyService.exe: lets the master control what runs as administrator on a slave.
//
//   --service                  how Windows starts it, see Service.h
//   --helper [settings.ini]    how the service starts it in the user's session, see Helper.h. With
//                              a settings file it can be tried without installing anything.
//   --install [settings.ini]   how Floofy turns it on, see Install.h
//   --uninstall
//   --install-display          how Floofy turns the virtual display on, see DisplayInstall.h
//   --update-display
//   --uninstall-display

#include "DisplayInstall.h"
#include "Helper.h"
#include "Install.h"
#include "Service.h"

#include <QCoreApplication>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

int main(int argc, char *argv[])
{
    if (argc > 1 && qstrcmp(argv[1], "--service") == 0)
        return Service::run();

    // Positions are physical pixels, on every monitor.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    QCoreApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    const QString mode = arguments.value(1);
    const QString settingsPath = arguments.value(2);
    if (mode == "--install")
        return Install::install(settingsPath);
    if (mode == "--uninstall")
        return Install::uninstall();
    if (mode == "--install-display")
        return DisplayInstall::install();
    if (mode == "--update-display")
        return DisplayInstall::update();
    if (mode == "--uninstall-display")
        return DisplayInstall::uninstall();
    if (mode == "--helper") {
        const std::optional<ServiceConfig> config = settingsPath.isEmpty() ? ServiceConfig::load()
                                                                           : ServiceConfig::fromSettings(settingsPath);
        if (!config)
            return ERROR_INVALID_DATA;
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); // the master's input goes first
        const Helper helper(*config);
        return app.exec();
    }
    return ERROR_INVALID_PARAMETER;
}
