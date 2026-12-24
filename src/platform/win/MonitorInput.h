#pragma once

#include <optional>

// The input (DisplayPort, HDMI, ...) the main display's monitor shows, over DDC/CI. The codes
// are those of the MCCS standard. A call can take a few hundred milliseconds, so never make one
// on the GUI, hook or network thread.
namespace MonitorInput {

std::optional<int> current(); // nullopt when the monitor does not answer
bool set(int input);

} // namespace MonitorInput
