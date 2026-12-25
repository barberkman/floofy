#include "InputDesktop.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

InputDesktop::~InputDesktop()
{
    if (!m_desktop)
        return;
    SetThreadDesktop(static_cast<HDESK>(m_original)); // a desktop in use cannot be closed
    CloseDesktop(static_cast<HDESK>(m_desktop));
}

bool InputDesktop::follow()
{
    const HDESK desktop = OpenInputDesktop(0, FALSE, GENERIC_ALL);
    if (!desktop)
        return false;
    wchar_t name[128] = {};
    GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), nullptr);
    if (m_desktop && m_name == name) {
        CloseDesktop(desktop);
        return true;
    }
    if (!m_original)
        m_original = GetThreadDesktop(GetCurrentThreadId());
    if (!SetThreadDesktop(desktop)) {
        CloseDesktop(desktop);
        return false;
    }
    if (m_desktop)
        CloseDesktop(static_cast<HDESK>(m_desktop));
    m_desktop = desktop;
    m_name = name;
    return true;
}
