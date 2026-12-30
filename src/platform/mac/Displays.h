#pragma once

#include <CoreGraphics/CoreGraphics.h>

#include <QPoint>

#include <vector>

// Where the displays are. macOS has every position in points, of which a Retina display shows each
// with several pixels, and all displays share one plane of them, with 0,0 at the main display's
// top-left. The rest of Floofy has pixels, as Windows does. So that both fit together, a pixel is
// that of the main display everywhere on a Mac: a point times the main display's scale.
//
// All thread-safe. What they tell is kept, and looked up again when macOS reports a change; that
// takes an event loop on the main thread, or a call of refresh().
namespace Displays {

struct State
{
    std::vector<CGRect> bounds; // in points, the main display first; without those that only mirror one
    double scale = 1;           // of the main display: its pixels per point
};

State state();
void refresh();

QPoint toPixels(const CGPoint &point);
CGPoint toPoints(const QPoint &pixel);

} // namespace Displays
