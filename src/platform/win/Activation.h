#pragma once

namespace Activation {

// Windows only lets the program the user just started put a window in front. Called by that
// program, this passes the right on, so an instance already running can bring its window up.
void allowOtherProcessToFront();

} // namespace Activation
