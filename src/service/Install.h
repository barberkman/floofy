#pragma once

#include <QString>

// Turning the service on and off. Both need administrator rights and return a Windows error code,
// 0 when they worked; Floofy gets it as the exit code.
namespace Install {

// Copies the service to Program Files, where only administrators can change it, and starts it.
// settingsPath: Floofy's settings.ini with the port and key to use; empty keeps the ones the
// service has, for an update.
int install(const QString &settingsPath);
int uninstall();

} // namespace Install
