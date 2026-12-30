#pragma once

#include <functional>

namespace Activation {

// Windows only lets the program the user just started put a window in front. Called by that
// program, this passes the right on, so an instance already running can bring its window up.
void allowOtherProcessToFront();

// macOS does not start a program that is running a second time when its icon is clicked, but tells the
// first one. That then calls this.
void whenOpenedAgain(std::function<void()> then);

// macOS slows down programs that show no window, which is how Floofy works most of the time. Not
// after this. Windows does nothing of the kind.
void keepResponsive();

} // namespace Activation
