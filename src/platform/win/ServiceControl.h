#pragma once

#include <QLocalSocket>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimer>

// Floofy's side of the service that runs FloofyService.exe: turns it on and off, which Windows
// asks an administrator to approve, and follows what it reports while a slave uses it.
class ServiceControl : public QObject
{
    Q_OBJECT

public:
    explicit ServiceControl(QObject *parent = nullptr);
    ~ServiceControl() override;

    // The service runs another build of FloofyService.exe than the one next to this Floofy.
    static bool outdated();

    // One at a time; the outcome arrives through finished(). settingsPath: see Install::install().
    void install(const QString &settingsPath);
    void uninstall();
    // The virtual display's driver, see DisplayInstall.h. It has nothing to do with the service, but
    // the same program installs it.
    void installDisplay();
    void uninstallDisplay();

    // Follow the service's status and have it listen for the master, or not.
    void follow(bool listen);
    // Have it stop listening, and stop following it.
    void leave();

signals:
    void finished(bool ok, const QString &error);
    // reachable: the service answers. master: the address of the connected master, or empty.
    // viewing: it is looking at this PC's screen.
    void statusChanged(bool reachable, bool listening, const QString &error, const QString &master, bool viewing);

private:
    void run(const QString &arguments);
    void sendCommand();

    QThreadPool m_pool; // waiting for the elevated process blocks
    QLocalSocket m_socket;
    QTimer m_retry;
    bool m_following = false;
    bool m_listen = false; // what the service was told last, or is as soon as it answers
};
