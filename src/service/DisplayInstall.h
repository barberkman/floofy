#pragma once

// Turning the virtual display on and off, see driver/README.md. Both need administrator rights and
// return a Windows error code, 0 when they worked; Floofy gets it as the exit code.
namespace DisplayInstall {

// Has Windows trust the driver's signer, which can sign nothing else any more, and installs the
// driver from the folder "display" next to this program. Also for an update.
int install();
// For the installer: does that only when the driver is installed and another one than that in the
// folder. Otherwise the displays do not even flicker.
int update();
// Removes the driver and the trust again.
int uninstall();

} // namespace DisplayInstall
