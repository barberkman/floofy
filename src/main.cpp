#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QStandardPaths>
#include <QWindow>
#include <QtQml/qqmlextensionplugin.h>

#include <algorithm>

#include "app/AppController.h"
#include "app/Tray.h"
#include "platform/Activation.h"
#include "platform/Autostart.h"

#ifdef FLOOFY_HAS_TEST_AGENT
#include "QmlTestAgent.h"
#endif

Q_IMPORT_QML_PLUGIN(QmlDesignSystemPlugin)

namespace {
constexpr int kQuitMs = 15000; // for --quit: a file that is being written may take a moment
constexpr char kQuit[] = "quit"; // what it tells the running instance
}

int main(int argc, char *argv[])
{
#ifdef Q_OS_MACOS
    // Qt would bring Floofy to the front when it starts, away from what the user is doing.
    if (std::any_of(argv, argv + argc, [](const char *argument) { return qstrcmp(argument, "--tray") == 0; }))
        qputenv("QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM", "1");
#endif
    // QApplication rather than QGuiApplication: the tray icon and the file picker are Qt Widgets.
    QApplication app(argc, argv);
    // The window comes and goes; only Quit in the tray menu ends the app.
    QApplication::setQuitOnLastWindowClosed(false);

#ifdef FLOOFY_HAS_TEST_AGENT
    QML_TEST_AGENT_INSTALL();
#endif

    // --profile <name> gives an instance its own settings, lock and receive folder, so a
    // master and slaves can run side by side on one PC for testing.
    QCommandLineParser parser;
    const QCommandLineOption profileOption("profile", "Use a separate settings profile.", "name");
    parser.addOption(profileOption);
    const QCommandLineOption trayOption("tray", "Start without showing the window, for a start with the system.");
    parser.addOption(trayOption);
    // For the installer.
    const QCommandLineOption quitOption("quit", "End the Floofy that is running, and wait for that.");
    parser.addOption(quitOption);
    const QCommandLineOption autostartOption("autostart", "Set whether Floofy starts with the system.", "on|off");
    parser.addOption(autostartOption);
    parser.addHelpOption();
    parser.process(app);
    const QString profile = parser.value(profileOption);

    // Data lives in %APPDATA%/floofy[-profile], on a Mac in ~/Library/Application Support.
    QApplication::setApplicationName(profile.isEmpty() ? "floofy" : "floofy-" + profile);
    QApplication::setOrganizationName("");
    QApplication::setApplicationVersion(FLOOFY_VERSION);
    if (parser.isSet(autostartOption))
        return Autostart::set(profile, parser.value(autostartOption) == "on") ? 0 : 1;
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);

    // One instance per profile: a second one would fight over the same ports and hooks.
    // Starting Floofy again brings up the window of the instance that is already running,
    // which may be sitting in the tray.
    const QString instanceName = QApplication::applicationName() + "-instance";
    QLockFile lock(dataDir + "/instance.lock");
    if (parser.isSet(quitOption)) {
        if (lock.tryLock())
            return 0; // none is running
        QLocalSocket knock;
        knock.connectToServer(instanceName);
        if (knock.waitForConnected(1000)) {
            knock.write(kQuit);
            knock.write("\n");
            knock.waitForBytesWritten(1000);
        }
        return lock.tryLock(kQuitMs) ? 0 : 1;
    }
    if (!lock.tryLock()) {
        Activation::allowOtherProcessToFront();
        QLocalSocket knock;
        knock.connectToServer(instanceName);
        knock.waitForConnected(1000);
        return 0;
    }
    QLocalServer instanceServer;
    // On a Mac it stays behind when Floofy crashes. With the lock taken, nobody can be using it.
    QLocalServer::removeServer(instanceName);
    instanceServer.listen(instanceName);

    Activation::keepResponsive();
    AppController controller(dataDir, profile);

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    // Without a role there is a question to answer first.
    if (parser.isSet(trayOption) && controller.role() != AppController::Unset)
        engine.setInitialProperties({ { "visible", false } });
    engine.loadFromModule("Floofy", "Main");

    Tray tray(qobject_cast<QWindow *>(engine.rootObjects().value(0)));
    QObject::connect(&controller, &AppController::summaryChanged, &tray, [&tray](int state, const QString &detail) {
        tray.setState(Tray::State(state), detail);
    });
    QObject::connect(&controller, &AppController::monitorSwitchFailed, &tray, &Tray::showWarning);
    QObject::connect(&controller, &AppController::remoteDesktopsChanged, &tray, &Tray::setRemoteDesktops);
    QObject::connect(&controller, &AppController::updateAnnounced, &tray, &Tray::showUpdate);
    QObject::connect(&tray, &Tray::updateClicked, &controller, &AppController::settingsRequested);
    QObject::connect(&tray, &Tray::remoteDesktopRequested, &controller, [&controller, &tray](int slaveId) {
        tray.showWindow();
        controller.openRemoteDesktop(slaveId);
    });
    controller.updateSummary();
    controller.updateRemoteDesktops();
    Activation::whenOpenedAgain([&tray] { tray.showWindow(); });
    QObject::connect(&instanceServer, &QLocalServer::newConnection, &tray, [&instanceServer, &tray] {
        // Either it says that Floofy should end, or it leaves without a word and wants the window.
        while (QLocalSocket *knock = instanceServer.nextPendingConnection()) {
            const auto listen = [knock] {
                if (!knock->canReadLine() || knock->readLine().trimmed() != kQuit)
                    return;
                knock->disconnect(); // no window any more
                knock->deleteLater();
                QCoreApplication::quit();
            };
            const auto leave = [knock, listen, &tray] {
                if (knock->canReadLine())
                    return listen();
                knock->deleteLater();
                tray.showWindow();
            };
            QObject::connect(knock, &QLocalSocket::readyRead, &tray, listen);
            if (knock->state() == QLocalSocket::UnconnectedState)
                leave();
            else
                QObject::connect(knock, &QLocalSocket::disconnected, &tray, leave);
        }
    });
    return app.exec();
}
