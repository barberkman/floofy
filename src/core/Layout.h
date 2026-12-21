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
};

// The master's monitors and each slave's screen in one coordinate space (physical pixels),
// like Windows display settings. The cursor can cross wherever two rectangles touch.
struct Layout
{
    QList<QRect> monitors;
    QList<SlaveScreen> slaves;

    const SlaveScreen *slave(int id) const;
    const SlaveScreen *slaveAt(const QPoint &point) const;
    int monitorAt(const QPoint &point) const; // index, or -1
};

// Where a rectangle of `size` dropped at `desired` should sit: flush against the nearest edge
// of one of `others`, overlapping none of them, and sharing enough of the edge to cross easily.
QPoint snapToEdge(const QSize &size, const QPoint &desired, const QList<QRect> &others);

} // namespace floofy
