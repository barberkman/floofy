#include "platform/Screens.h"

#include "Displays.h"

namespace Screens {

QList<QRect> monitors()
{
    Displays::refresh();
    QList<QRect> result;
    for (const CGRect &bounds : Displays::state().bounds) {
        const QPoint end = Displays::toPixels(CGPointMake(CGRectGetMaxX(bounds), CGRectGetMaxY(bounds)));
        result.append(QRect(Displays::toPixels(bounds.origin), end - QPoint(1, 1)));
    }
    return result;
}

QRect desktop()
{
    QRect result;
    for (const QRect &monitor : monitors())
        result |= monitor;
    return result;
}

} // namespace Screens
