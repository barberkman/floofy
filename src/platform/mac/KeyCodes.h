#pragma once

#include <QtGlobal>

#include <optional>

// Between the keys of a Mac and what travels between PCs: Windows' scancodes and virtual-key codes.
// Both name the place of a key, not what it types. The modifiers are swapped so that shortcuts work
// with the same fingers: Command is Ctrl, Control is the Windows key and Option is Alt.
namespace KeyCodes {

struct WindowsKey
{
    quint16 scan = 0;
    quint16 vk = 0;
    bool extended = false;
};

// macKey: a virtual key code (kVK_...). nullopt for keys that Windows has not, such as Fn.
std::optional<WindowsKey> toWindows(quint16 macKey);
std::optional<quint16> toMac(int scan, int vk, bool extended);

// On an ISO keyboard, macOS has the codes of two keys the other way round: the one above Tab and the
// one next to the left Shift. This turns one into the other and leaves the rest alone.
quint16 swapForIso(quint16 macKey);

} // namespace KeyCodes
