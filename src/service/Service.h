#pragma once

// The Windows service itself. All it does is keep the helper running, as SYSTEM, in the session
// that has the screen and keyboard; it takes no input from anyone.
namespace Service {

// Hands the process to the service manager; returns when the service has stopped.
int run();

} // namespace Service
