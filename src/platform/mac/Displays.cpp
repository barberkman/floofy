#include "Displays.h"

#include "CfPtr.h"

#include <cmath>
#include <mutex>

namespace {

std::mutex s_mutex;
Displays::State s_state;

Displays::State lookUp()
{
    Displays::State state;
    CGDirectDisplayID ids[16];
    uint32_t count = 0;
    CGGetActiveDisplayList(16, ids, &count);
    for (uint32_t i = 0; i < count; ++i) {
        if (CGDisplayMirrorsDisplay(ids[i]) == kCGNullDirectDisplay)
            state.bounds.push_back(CGDisplayBounds(ids[i]));
    }
    const CfPtr<CGDisplayModeRef> mode(CGDisplayCopyDisplayMode(CGMainDisplayID()));
    if (mode && CGDisplayModeGetWidth(mode.get()) > 0)
        state.scale = double(CGDisplayModeGetPixelWidth(mode.get())) / double(CGDisplayModeGetWidth(mode.get()));
    return state;
}

void changed(CGDirectDisplayID, CGDisplayChangeSummaryFlags flags, void *)
{
    if (!(flags & kCGDisplayBeginConfigurationFlag))
        Displays::refresh();
}

void start()
{
    static const bool started = [] {
        CGDisplayRegisterReconfigurationCallback(changed, nullptr);
        Displays::refresh();
        return true;
    }();
    Q_UNUSED(started);
}

} // namespace

namespace Displays {

State state()
{
    start();
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_state;
}

void refresh()
{
    State state = lookUp();
    std::lock_guard<std::mutex> lock(s_mutex);
    s_state = std::move(state);
}

QPoint toPixels(const CGPoint &point)
{
    const double scale = state().scale;
    return QPoint(int(std::floor(point.x * scale)), int(std::floor(point.y * scale)));
}

CGPoint toPoints(const QPoint &pixel)
{
    const double scale = state().scale;
    return CGPointMake(pixel.x() / scale, pixel.y() / scale);
}

} // namespace Displays
