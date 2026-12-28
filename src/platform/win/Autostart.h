#pragma once

#include <QString>

// Starts Floofy, in the tray, when this user signs in to Windows.
namespace Autostart {

// profile: as in main(), empty for the usual one. Each has its own.
bool isOn(const QString &profile);
bool set(const QString &profile, bool on); // false when Windows did not take it

} // namespace Autostart
