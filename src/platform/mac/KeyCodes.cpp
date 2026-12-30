#include "KeyCodes.h"

#include <Carbon/Carbon.h> // kVK_

namespace {

struct Entry
{
    quint16 mac;
    KeyCodes::WindowsKey windows;
};

constexpr quint16 kMenuKey = 0x6E; // has no kVK_ name

constexpr Entry kKeys[] = {
    { kVK_Escape, { 0x01, 0x1B } },
    { kVK_ANSI_1, { 0x02, '1' } }, { kVK_ANSI_2, { 0x03, '2' } }, { kVK_ANSI_3, { 0x04, '3' } },
    { kVK_ANSI_4, { 0x05, '4' } }, { kVK_ANSI_5, { 0x06, '5' } }, { kVK_ANSI_6, { 0x07, '6' } },
    { kVK_ANSI_7, { 0x08, '7' } }, { kVK_ANSI_8, { 0x09, '8' } }, { kVK_ANSI_9, { 0x0A, '9' } },
    { kVK_ANSI_0, { 0x0B, '0' } }, { kVK_ANSI_Minus, { 0x0C, 0xBD } }, { kVK_ANSI_Equal, { 0x0D, 0xBB } },
    { kVK_Delete, { 0x0E, 0x08 } }, { kVK_Tab, { 0x0F, 0x09 } },
    { kVK_ANSI_Q, { 0x10, 'Q' } }, { kVK_ANSI_W, { 0x11, 'W' } }, { kVK_ANSI_E, { 0x12, 'E' } },
    { kVK_ANSI_R, { 0x13, 'R' } }, { kVK_ANSI_T, { 0x14, 'T' } }, { kVK_ANSI_Y, { 0x15, 'Y' } },
    { kVK_ANSI_U, { 0x16, 'U' } }, { kVK_ANSI_I, { 0x17, 'I' } }, { kVK_ANSI_O, { 0x18, 'O' } },
    { kVK_ANSI_P, { 0x19, 'P' } }, { kVK_ANSI_LeftBracket, { 0x1A, 0xDB } }, { kVK_ANSI_RightBracket, { 0x1B, 0xDD } },
    { kVK_Return, { 0x1C, 0x0D } },
    { kVK_ANSI_A, { 0x1E, 'A' } }, { kVK_ANSI_S, { 0x1F, 'S' } }, { kVK_ANSI_D, { 0x20, 'D' } },
    { kVK_ANSI_F, { 0x21, 'F' } }, { kVK_ANSI_G, { 0x22, 'G' } }, { kVK_ANSI_H, { 0x23, 'H' } },
    { kVK_ANSI_J, { 0x24, 'J' } }, { kVK_ANSI_K, { 0x25, 'K' } }, { kVK_ANSI_L, { 0x26, 'L' } },
    { kVK_ANSI_Semicolon, { 0x27, 0xBA } }, { kVK_ANSI_Quote, { 0x28, 0xDE } }, { kVK_ANSI_Grave, { 0x29, 0xC0 } },
    { kVK_ANSI_Backslash, { 0x2B, 0xDC } },
    { kVK_ANSI_Z, { 0x2C, 'Z' } }, { kVK_ANSI_X, { 0x2D, 'X' } }, { kVK_ANSI_C, { 0x2E, 'C' } },
    { kVK_ANSI_V, { 0x2F, 'V' } }, { kVK_ANSI_B, { 0x30, 'B' } }, { kVK_ANSI_N, { 0x31, 'N' } },
    { kVK_ANSI_M, { 0x32, 'M' } }, { kVK_ANSI_Comma, { 0x33, 0xBC } }, { kVK_ANSI_Period, { 0x34, 0xBE } },
    { kVK_ANSI_Slash, { 0x35, 0xBF } }, { kVK_ISO_Section, { 0x56, 0xE2 } },
    { kVK_Space, { 0x39, 0x20 } }, { kVK_CapsLock, { 0x3A, 0x14 } },

    { kVK_Shift, { 0x2A, 0xA0 } }, { kVK_RightShift, { 0x36, 0xA1 } },
    { kVK_Command, { 0x1D, 0xA2 } }, { kVK_RightCommand, { 0x1D, 0xA3, true } },
    { kVK_Option, { 0x38, 0xA4 } }, { kVK_RightOption, { 0x38, 0xA5, true } },
    { kVK_Control, { 0x5B, 0x5B, true } }, { kVK_RightControl, { 0x5C, 0x5C, true } },
    { kMenuKey, { 0x5D, 0x5D, true } },

    { kVK_F1, { 0x3B, 0x70 } }, { kVK_F2, { 0x3C, 0x71 } }, { kVK_F3, { 0x3D, 0x72 } }, { kVK_F4, { 0x3E, 0x73 } },
    { kVK_F5, { 0x3F, 0x74 } }, { kVK_F6, { 0x40, 0x75 } }, { kVK_F7, { 0x41, 0x76 } }, { kVK_F8, { 0x42, 0x77 } },
    { kVK_F9, { 0x43, 0x78 } }, { kVK_F10, { 0x44, 0x79 } }, { kVK_F11, { 0x57, 0x7A } }, { kVK_F12, { 0x58, 0x7B } },
    // Where a PC's keyboard has Print Screen, Scroll Lock and Pause. Its keys have these codes on a Mac.
    { kVK_F13, { 0x37, 0x2C, true } }, { kVK_F14, { 0x46, 0x91 } }, { kVK_F15, { 0x45, 0x13 } },
    { kVK_F16, { 0x67, 0x7F } }, { kVK_F17, { 0x68, 0x80 } }, { kVK_F18, { 0x69, 0x81 } }, { kVK_F19, { 0x6A, 0x82 } },
    { kVK_F20, { 0x6B, 0x83 } },

    { kVK_Help, { 0x52, 0x2D, true } }, { kVK_ForwardDelete, { 0x53, 0x2E, true } }, // Help: where Insert is
    { kVK_Home, { 0x47, 0x24, true } }, { kVK_End, { 0x4F, 0x23, true } },
    { kVK_PageUp, { 0x49, 0x21, true } }, { kVK_PageDown, { 0x51, 0x22, true } },
    { kVK_UpArrow, { 0x48, 0x26, true } }, { kVK_DownArrow, { 0x50, 0x28, true } },
    { kVK_LeftArrow, { 0x4B, 0x25, true } }, { kVK_RightArrow, { 0x4D, 0x27, true } },

    { kVK_ANSI_KeypadClear, { 0x45, 0x90 } }, // where Num Lock is
    { kVK_ANSI_KeypadDivide, { 0x35, 0x6F, true } }, { kVK_ANSI_KeypadMultiply, { 0x37, 0x6A } },
    { kVK_ANSI_KeypadMinus, { 0x4A, 0x6D } }, { kVK_ANSI_KeypadPlus, { 0x4E, 0x6B } },
    { kVK_ANSI_KeypadEnter, { 0x1C, 0x0D, true } }, { kVK_ANSI_KeypadDecimal, { 0x53, 0x6E } },
    { kVK_ANSI_Keypad0, { 0x52, 0x60 } }, { kVK_ANSI_Keypad1, { 0x4F, 0x61 } }, { kVK_ANSI_Keypad2, { 0x50, 0x62 } },
    { kVK_ANSI_Keypad3, { 0x51, 0x63 } }, { kVK_ANSI_Keypad4, { 0x4B, 0x64 } }, { kVK_ANSI_Keypad5, { 0x4C, 0x65 } },
    { kVK_ANSI_Keypad6, { 0x4D, 0x66 } }, { kVK_ANSI_Keypad7, { 0x47, 0x67 } }, { kVK_ANSI_Keypad8, { 0x48, 0x68 } },
    { kVK_ANSI_Keypad9, { 0x49, 0x69 } },
};

constexpr int kRightShift = 0xA1;
constexpr int kNumLock = 0x90;
constexpr int kNumLockScan = 0x45; // Pause has it as well

} // namespace

namespace KeyCodes {

std::optional<WindowsKey> toWindows(quint16 macKey)
{
    for (const Entry &entry : kKeys) {
        if (entry.mac == macKey)
            return entry.windows;
    }
    return std::nullopt;
}

std::optional<quint16> toMac(int scan, int vk, bool extended)
{
    // Windows reports these two as extended although their scancodes are not.
    if (vk == kRightShift || vk == kNumLock)
        extended = false;
    for (const Entry &entry : kKeys) {
        // Without a scancode there is only the other code to go by.
        const bool same = scan != 0 ? entry.windows.scan == scan && entry.windows.extended == extended
                                          && (scan != kNumLockScan || entry.windows.vk == vk)
                                    : entry.windows.vk == vk;
        if (same)
            return entry.mac;
    }
    return std::nullopt;
}

quint16 swapForIso(quint16 macKey)
{
    return macKey == kVK_ISO_Section ? kVK_ANSI_Grave : macKey == kVK_ANSI_Grave ? kVK_ISO_Section : macKey;
}

} // namespace KeyCodes
