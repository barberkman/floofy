#include "platform/Activation.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace Activation {

void allowOtherProcessToFront()
{
    AllowSetForegroundWindow(ASFW_ANY);
}

} // namespace Activation
