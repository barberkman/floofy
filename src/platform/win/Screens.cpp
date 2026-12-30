#include "platform/Screens.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace Screens {

QList<QRect> monitors()
{
    QList<QRect> result;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, LPRECT rect, LPARAM data) -> BOOL {
        auto *list = reinterpret_cast<QList<QRect> *>(data);
        list->append(QRect(rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    return result;
}

QRect desktop()
{
    return QRect(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                 GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
}

} // namespace Screens
