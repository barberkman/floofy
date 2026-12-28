#pragma once

#include "Protocol.h"

#include <QSize>

#include <algorithm>

// The sizes around a view of a slave's screen, in pixels.
namespace floofy {

// Smaller, a Windows desktop is of no use: its windows and menus do not fit. A larger one would be
// scaled down on the way, as H.264 has no more room (see VideoEncoder).
constexpr QSize kSmallestDesktop(800, 600);
constexpr QSize kLargestDesktop(4096, 2304);

// What to ask a slave for so that its desktop fills that area, in the master's scale (ratio, 1.5
// for 150 %). Its size is even, as the video needs. Beyond the limits it keeps the area's shape if
// it can, and the picture is scaled.
inline ViewRequest viewRequestFor(quint8 mode, const QSize &area, double ratio, double refreshRate)
{
    ViewRequest request;
    request.mode = mode;
    if (area.isEmpty() || (mode != ViewMode::FitAlone && mode != ViewMode::FitBeside))
        return request;
    const double grow = std::max({ 1.0, double(kSmallestDesktop.width()) / area.width(),
                                   double(kSmallestDesktop.height()) / area.height() });
    const double shrink = std::min({ 1.0, kLargestDesktop.width() / (area.width() * grow),
                                     kLargestDesktop.height() / (area.height() * grow) });
    const auto length = [&](int area, int smallest, int largest) {
        return std::clamp(int(area * grow * shrink + 0.001), smallest, largest) & ~1;
    };
    request.width = length(area.width(), kSmallestDesktop.width(), kLargestDesktop.width());
    request.height = length(area.height(), kSmallestDesktop.height(), kLargestDesktop.height());
    // Text keeps its size when a desktop with fewer pixels is stretched over the area. When there
    // are more of them it gets smaller: that is what makes the room.
    request.scale = quint16(std::clamp(qRound(ratio * shrink * 100), 100, 500));
    request.refresh = quint16(std::clamp(qRound(refreshRate), 30, 240));
    return request;
}

// How large a screen's picture is drawn in an area: as large as fits. One that only lacks the odd
// pixel is left as it is, because stretching would blur it.
inline QSize pictureSizeIn(const QSize &area, const QSize &screen)
{
    const QSize rest = area - screen;
    if (rest.width() >= 0 && rest.width() <= 1 && rest.height() >= 0 && rest.height() <= 1)
        return screen;
    return screen.scaled(area, Qt::KeepAspectRatio);
}

} // namespace floofy
