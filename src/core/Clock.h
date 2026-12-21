#pragma once

#include <QtGlobal>

#include <chrono>

namespace floofy {

// Monotonic time in microseconds, for latency measurements and timeouts.
inline quint64 nowUs()
{
    using namespace std::chrono;
    return quint64(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

} // namespace floofy
