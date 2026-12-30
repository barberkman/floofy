// What Floofy does on Windows only. The settings do not offer any of it on a Mac.

#include "platform/InstallerRun.h"
#include "platform/MonitorInput.h"
#include "platform/ServiceControl.h"

// Updates: there is no installer for a Mac.
struct InstallerRun::Running
{
};

InstallerRun::InstallerRun(QObject *parent)
    : QObject(parent)
{
}

InstallerRun::~InstallerRun() = default;

bool InstallerRun::start(const floofy::Release &, const QString &)
{
    return false;
}

// The monitor's input: a Mac has no public way to talk to a monitor.
std::optional<int> MonitorInput::current()
{
    return std::nullopt;
}

bool MonitorInput::set(int)
{
    return false;
}

// The service: once the user has allowed Floofy to make input, it reaches every program, also those
// that run as administrator.
ServiceControl::ServiceControl(QObject *parent)
    : QObject(parent)
{
}

ServiceControl::~ServiceControl() = default;

bool ServiceControl::outdated()
{
    return false;
}

void ServiceControl::install(const QString &)
{
    emit finished(false, QString());
}

void ServiceControl::uninstall()
{
    emit finished(false, QString());
}

void ServiceControl::installDisplay()
{
    emit finished(false, QString());
}

void ServiceControl::uninstallDisplay()
{
    emit finished(false, QString());
}

void ServiceControl::follow(bool)
{
}

void ServiceControl::leave()
{
}
