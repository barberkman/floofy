#include "platform/MonitorInput.h"

#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <lowlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>

namespace {

constexpr BYTE kInputSource = 0x60; // the VCP code of the input selection

// Runs `call` with the main display's monitor until it succeeds. Monitors now and then ignore a
// DDC/CI request, so it is tried three times.
template <typename Call>
bool withMonitor(Call call)
{
    const HMONITOR display = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    DWORD count = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(display, &count) || count == 0)
        return false;
    std::vector<PHYSICAL_MONITOR> monitors(count);
    if (!GetPhysicalMonitorsFromHMONITOR(display, count, monitors.data()))
        return false;
    bool ok = false;
    for (int attempt = 0; attempt < 3 && !ok; ++attempt) {
        if (attempt > 0)
            Sleep(100);
        ok = call(monitors[0].hPhysicalMonitor);
    }
    DestroyPhysicalMonitors(count, monitors.data());
    return ok;
}

} // namespace

namespace MonitorInput {

std::optional<int> current()
{
    DWORD value = 0;
    const bool ok = withMonitor([&value](HANDLE monitor) {
        return GetVCPFeatureAndVCPFeatureReply(monitor, kInputSource, nullptr, &value, nullptr) != FALSE;
    });
    if (!ok)
        return std::nullopt;
    return int(value & 0xff); // some monitors put other data in the high byte
}

bool set(int input)
{
    return withMonitor([input](HANDLE monitor) {
        return SetVCPFeature(monitor, kInputSource, DWORD(input)) != FALSE;
    });
}

} // namespace MonitorInput
