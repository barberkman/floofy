#include "Layout.h"

namespace floofy {

const SlaveScreen *Layout::slave(int id) const
{
    for (const SlaveScreen &s : slaves) {
        if (s.id == id)
            return &s;
    }
    return nullptr;
}

const SlaveScreen *Layout::slaveAt(const QPoint &point) const
{
    for (const SlaveScreen &s : slaves) {
        if (s.rect.contains(point))
            return &s;
    }
    return nullptr;
}

int Layout::monitorAt(const QPoint &point) const
{
    for (int i = 0; i < monitors.size(); ++i) {
        if (monitors[i].contains(point))
            return i;
    }
    return -1;
}

namespace {

// Two touching screens must share at least this much of the edge (or all of the shorter one).
constexpr int kMinShared = 200;

// Slides `value` within [low, high], then pulls it onto `start` or `end` when it is close, so
// screens line up exactly when dropped nearly aligned.
int place(int value, int low, int high, int start, int end, int tolerance)
{
    value = qBound(low, value, high);
    if (qAbs(value - start) <= tolerance)
        return start;
    if (qAbs(value - end) <= tolerance)
        return end;
    return value;
}

} // namespace

QPoint snapToEdge(const QSize &size, const QPoint &desired, const QList<QRect> &others)
{
    const int w = size.width();
    const int h = size.height();
    QPoint best = desired;
    qint64 bestDistance = -1;

    const auto consider = [&](const QPoint &topLeft) {
        const QRect rect(topLeft, size);
        for (const QRect &other : others) {
            if (rect.intersects(other))
                return;
        }
        const qint64 dx = topLeft.x() - desired.x();
        const qint64 dy = topLeft.y() - desired.y();
        const qint64 distance = dx * dx + dy * dy;
        if (bestDistance < 0 || distance < bestDistance) {
            best = topLeft;
            bestDistance = distance;
        }
    };

    for (const QRect &o : others) {
        const int right = o.x() + o.width();
        const int bottom = o.y() + o.height();
        const int sharedV = qMin(kMinShared, qMin(h, o.height()));
        const int sharedH = qMin(kMinShared, qMin(w, o.width()));
        const int y = place(desired.y(), o.y() - h + sharedV, bottom - sharedV,
                            o.y(), bottom - h, qMax(h, o.height()) / 16);
        const int x = place(desired.x(), o.x() - w + sharedH, right - sharedH,
                            o.x(), right - w, qMax(w, o.width()) / 16);
        consider(QPoint(right, y));     // right of o
        consider(QPoint(o.x() - w, y)); // left of o
        consider(QPoint(x, bottom));    // below o
        consider(QPoint(x, o.y() - h)); // above o
    }
    return best;
}

} // namespace floofy
