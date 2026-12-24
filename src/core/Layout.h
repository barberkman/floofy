#pragma once

#include <QList>
#include <QPoint>
#include <QRect>
#include <QSize>

namespace floofy {

struct SlaveScreen
{
    int id = 0;
    QRect rect; // where the slave's screen sits, in the master's coordinate space
    // The slave is another input of the master's main display, so its rect is that display's.
    bool shared = false;
    QSize size; // only when shared: the slave's own resolution, which may differ from the rect's
};

// The master's monitors and each slave's screen in one coordinate space (physical pixels),
// like Windows display settings. The cursor can cross wherever two rectangles touch. Only a
// shared slave overlaps a monitor.
struct Layout
{
    QList<QRect> monitors;
    QList<SlaveScreen> slaves;

    const SlaveScreen *slave(int id) const;
    int monitorAt(const QPoint &point) const; // index, or -1
};

// Where a rectangle of `size` dropped at `desired` should sit: flush against the nearest edge
// of one of `others`, overlapping none of them, and sharing enough of the edge to cross easily.
QPoint snapToEdge(const QSize &size, const QPoint &desired, const QList<QRect> &others);

} // namespace floofy
