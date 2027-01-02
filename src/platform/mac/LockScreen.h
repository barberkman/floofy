#pragma once

// The lock screen of the user who is logged in. It belongs to their session, so Floofy can capture it
// and type on it like on any other window, with the same permissions.
namespace LockScreen {

bool isUp(); // thread-safe

} // namespace LockScreen
