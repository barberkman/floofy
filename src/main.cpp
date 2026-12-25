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

#include "app/AppController.h"
#include "app/Tray.h"
#include "platform/win/Activation.h"

#ifdef FLOOFY_HAS_TEST_AGENT
#include "QmlTestAgent.h"
#endif

Q_IMPORT_QML_PLUGIN(Bites_DesignSystemPlugin)

int main(int argc, char *argv[])
{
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
    parser.addHelpOption();
    parser.process(app);
    const QString profile = parser.value(profileOption);

    // Data lives in %APPDATA%/floofy[-profile] (QStandardPaths::AppDataLocation).
    QApplication::setApplicationName(profile.isEmpty() ? "floofy" : "floofy-" + profile);
    QApplication::setOrganizationName("");
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);

    // One instance per profile: a second one would fight over the same ports and hooks.
    // Starting Floofy again brings up the window of the instance that is already running,
    // which may be sitting in the tray.
    const QString instanceName = QApplication::applicationName() + "-instance";
    QLockFile lock(dataDir + "/instance.lock");
    if (!lock.tryLock()) {
        Activation::allowOtherProcessToFront();
        QLocalSocket knock;
        knock.connectToServer(instanceName);
        knock.waitForConnected(1000);
        return 0;
    }
    QLocalServer instanceServer;
    instanceServer.listen(instanceName);

    AppController controller(dataDir, profile);

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Floofy", "Main");

    Tray tray(qobject_cast<QWindow *>(engine.rootObjects().value(0)));
    QObject::connect(&controller, &AppController::summaryChanged, &tray, [&tray](int state, const QString &detail) {
        tray.setState(Tray::State(state), detail);
    });
    QObject::connect(&controller, &AppController::monitorSwitchFailed, &tray, &Tray::showWarning);
    QObject::connect(&controller, &AppController::remoteDesktopsChanged, &tray, &Tray::setRemoteDesktops);
    QObject::connect(&tray, &Tray::remoteDesktopRequested, &controller, [&controller, &tray](int slaveId) {
        tray.showWindow();
        controller.openRemoteDesktop(slaveId);
    });
    controller.updateSummary();
    controller.updateRemoteDesktops();
    QObject::connect(&instanceServer, &QLocalServer::newConnection, &tray, [&instanceServer, &tray] {
        while (QLocalSocket *knock = instanceServer.nextPendingConnection())
            knock->deleteLater();
        tray.showWindow();
    });
    return app.exec();
}
