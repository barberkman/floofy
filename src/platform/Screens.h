#pragma once

#include <QList>
#include <QRect>

// The PC's monitors in physical pixels, in the system's own desktop coordinates. Qt's screen
// geometry is in scaled units that differ per monitor, which the hooks cannot use. On a Mac they are
// pixels of the main display, see mac/Displays.h.
namespace Screens {

QList<QRect> monitors();
QRect desktop(); // the rectangle around all monitors

} // namespace Screens
