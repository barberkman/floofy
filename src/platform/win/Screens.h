#pragma once

#include <QList>
#include <QRect>

// The PC's monitors in physical pixels, in Windows' own desktop coordinates. Qt's screen
// geometry is in scaled units that differ per monitor, which the hooks cannot use.
namespace Screens {

QList<QRect> monitors();
QRect desktop(); // the rectangle around all monitors

} // namespace Screens
