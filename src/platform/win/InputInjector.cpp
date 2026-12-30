#include "platform/InputInjector.h"

#include "core/Protocol.h"

#include <QSet>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {

// An absolute move. SendInput wants 0..65535 across the whole desktop; aiming at the middle
// of the pixel keeps rounding from landing one pixel off.
INPUT moveInput(int x, int y)
{
    const qint64 width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const qint64 height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dx = LONG((qint64(x) * 65536 + 32768) / qMax<qint64>(width, 1));
    input.mi.dy = LONG((qint64(y) * 65536 + 32768) / qMax<qint64>(height, 1));
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    return input;
}

INPUT buttonInput(int button, bool down)
{
    INPUT input = {};
    input.type = INPUT_MOUSE;
    switch (button) {
    case floofy::Button::Left: input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; break;
    case floofy::Button::Right: input.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; break;
    case floofy::Button::Middle: input.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
    case floofy::Button::X1:
    case floofy::Button::X2:
        input.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
        input.mi.mouseData = button == floofy::Button::X1 ? XBUTTON1 : XBUTTON2;
        break;
    }
    return input;
}

// Keys go by scancode, so this PC's own keyboard layout decides what they type. A key
// without a scancode (some media keys) goes by virtual-key code instead.
INPUT keyInput(int scan, int vk, bool down, bool extended)
{
    // Windows marks these two as extended although their scancodes are not; sent that way they
    // are no key at all.
    if (vk == VK_RSHIFT || vk == VK_NUMLOCK)
        extended = false;
    // Pause is reported with the scancode of Num Lock.
    if (vk == VK_PAUSE)
        scan = 0;

    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    if (scan != 0) {
        input.ki.wScan = WORD(scan);
        input.ki.dwFlags = KEYEVENTF_SCANCODE;
    } else {
        input.ki.wVk = WORD(vk);
    }
    if (extended)
        input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    if (!down)
        input.ki.dwFlags |= KEYEVENTF_KEYUP;
    return input;
}

} // namespace

struct InputInjector::Private
{
    QSet<quint32> keysDown; // scan | extended << 16 | vk << 17
    quint8 buttonsDown = 0;
};

InputInjector::InputInjector(QObject *parent)
    : QObject(parent)
    , d(std::make_unique<Private>())
{
}

InputInjector::~InputInjector() = default;

void InputInjector::enter(int x, int y)
{
    move(x, y);
}

void InputInjector::move(int x, int y)
{
    INPUT input = moveInput(x, y);
    SendInput(1, &input, sizeof(INPUT));
}

// The click carries the cursor position, so it lands where the master clicked even when the
// last move is still on its way.
void InputInjector::button(int button, bool down, int x, int y)
{
    const quint8 bit = quint8(1u << (button & 7));
    if (down)
        d->buttonsDown |= bit;
    else
        d->buttonsDown &= ~bit;
    INPUT inputs[2] = { moveInput(x, y), buttonInput(button, down) };
    SendInput(2, inputs, sizeof(INPUT));
}

void InputInjector::wheel(int delta, bool horizontal, int x, int y)
{
    INPUT inputs[2] = { moveInput(x, y), {} };
    inputs[1].type = INPUT_MOUSE;
    inputs[1].mi.dwFlags = horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    inputs[1].mi.mouseData = DWORD(delta);
    SendInput(2, inputs, sizeof(INPUT));
}

void InputInjector::key(int scan, int vk, bool down, bool extended)
{
    const quint32 id = quint32(scan) | quint32(extended) << 16 | quint32(vk) << 17;
    if (down)
        d->keysDown.insert(id);
    else
        d->keysDown.remove(id);
    INPUT input = keyInput(scan, vk, down, extended);
    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::leave()
{
    for (quint32 id : std::as_const(d->keysDown)) {
        INPUT input = keyInput(int(id & 0xffff), int(id >> 17), false, (id >> 16) & 1);
        SendInput(1, &input, sizeof(INPUT));
    }
    d->keysDown.clear();
    for (int button = floofy::Button::Left; button <= floofy::Button::X2; ++button) {
        if (d->buttonsDown & (1u << button)) {
            INPUT input = buttonInput(button, false);
            SendInput(1, &input, sizeof(INPUT));
        }
    }
    d->buttonsDown = 0;
}
