// Manual check, not part of ctest because it moves the real mouse cursor for a moment:
// does InputInjector put the cursor on exactly the pixel it is told to, and does every special
// key come out as the key that was pressed?
//
//   cmake --build --preset debug --target check_injector
//   build\Debug\check_injector.exe        (Qt's bin folder on PATH)

#include "platform/win/InjectorThread.h"
#include "platform/win/Screens.h"

#include <QGuiApplication>

#include <atomic>
#include <cstdio>
#include <iterator>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {

struct KeySeen { DWORD vk = 0; DWORD scan = 0; bool extended = false; };
KeySeen s_seen;
std::atomic<int> s_seenCount{ 0 };

// Notes every injected key press and swallows it, so no application gets any of them.
LRESULT CALLBACK keyHook(int code, WPARAM wParam, LPARAM lParam)
{
    const auto *info = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lParam);
    if (code != HC_ACTION || !(info->flags & LLKHF_INJECTED))
        return CallNextHookEx(nullptr, code, wParam, lParam);
    if (!(info->flags & LLKHF_UP)) {
        s_seen = { info->vkCode, info->scanCode, (info->flags & LLKHF_EXTENDED) != 0 };
        ++s_seenCount;
    }
    return 1;
}

// Presses a key through `press` and returns what the hook saw; vk is 0 when nothing arrived.
template <class Press> KeySeen seenAfter(Press press)
{
    const int before = s_seenCount;
    press();
    for (int i = 0; i < 50 && s_seenCount == before; ++i)
        Sleep(2);
    return s_seenCount != before ? s_seen : KeySeen();
}

// For each key: what does a hook like the master's report for it, and which key comes out when
// InputInjector is given exactly that?
int checkKeys()
{
    struct Key { const char *name; WORD scan; bool extended; WORD vk; }; // vk: sent by that instead
    static const Key keys[] = {
        { "Left Shift", 0x2A }, { "Right Shift", 0x36 }, { "Left Ctrl", 0x1D }, { "Right Ctrl", 0x1D, true },
        { "Left Alt", 0x38 }, { "Right Alt", 0x38, true }, { "Left Win", 0x5B, true }, { "Right Win", 0x5C, true },
        { "Menu", 0x5D, true }, { "Caps Lock", 0x3A }, { "Num Lock", 0x45 }, { "Scroll Lock", 0x46 },
        { "Pause", 0, false, VK_PAUSE }, { "Break", 0x46, true }, { "Print Screen", 0x37, true },
        { "Insert", 0x52, true }, { "Delete", 0x53, true }, { "Home", 0x47, true }, { "End", 0x4F, true },
        { "Page Up", 0x49, true }, { "Page Down", 0x51, true }, { "Up", 0x48, true }, { "Down", 0x50, true },
        { "Left", 0x4B, true }, { "Right", 0x4D, true }, { "Num Enter", 0x1C, true }, { "Num /", 0x35, true },
        { "Num *", 0x37 }, { "Num 7", 0x47 }, { "Esc", 0x01 }, { "Tab", 0x0F }, { "Backspace", 0x0E },
        { "Enter", 0x1C }, { "Space", 0x39 }, { "F1", 0x3B }, { "F12", 0x58 }, { "< >", 0x56 },
    };

    InputInjector injector;
    int failures = 0;
    const auto check = [&](const char *name, const KeySeen &pressed) {
        const auto send = [&](bool down) {
            injector.key(int(pressed.scan), int(pressed.vk), down, pressed.extended);
        };
        const KeySeen got = seenAfter([&] { send(true); });
        send(false);
        const bool ok = pressed.vk != 0 && got.vk == pressed.vk;
        failures += !ok;
        std::printf("%s  %-22s pressed vk %02lX (scan %02lX%s)  got vk %02lX\n", ok ? "ok  " : "FAIL", name,
                    pressed.vk, pressed.scan, pressed.extended ? ", extended" : "", got.vk);
    };
    for (const Key &key : keys) {
        INPUT input = {};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = key.vk;
        input.ki.wScan = key.vk ? WORD(MapVirtualKeyW(key.vk, MAPVK_VK_TO_VSC)) : key.scan;
        input.ki.dwFlags = (key.vk ? 0 : KEYEVENTF_SCANCODE) | (key.extended ? KEYEVENTF_EXTENDEDKEY : 0);
        const KeySeen pressed = seenAfter([&] { SendInput(1, &input, sizeof(INPUT)); });
        input.ki.dwFlags |= KEYEVENTF_KEYUP;
        SendInput(1, &input, sizeof(INPUT));
        check(key.name, pressed);
    }
    // Pause and Num Lock share a scancode, and a keyboard may report Num Lock as extended.
    check("Pause (scan 45)", { VK_PAUSE, 0x45, false });
    check("Num Lock (extended)", { VK_NUMLOCK, 0x45, true });
    return failures;
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv); // makes the process DPI-aware, like the real app

    POINT original = {};
    if (!GetCursorPos(&original)) {
        std::printf("The desktop is locked or not interactive; run this again after unlocking.\n");
        return 2;
    }

    const QRect desktop = Screens::desktop();
    const QList<QRect> monitors = Screens::monitors();
    std::printf("desktop %dx%d at (%d,%d), %d monitor(s)\n", desktop.width(), desktop.height(),
                desktop.x(), desktop.y(), int(monitors.size()));

    InputInjector injector;
    InjectorThread thread; // how the service does it
    int failures = 0;
    for (const QRect &monitor : monitors) {
        // Corners and a few points inside each monitor, as positions on the whole desktop.
        const QRect m = monitor.translated(-desktop.topLeft());
        const QPoint points[] = { m.topLeft(), m.bottomRight(), m.center(),
                                  m.topLeft() + QPoint(123, 457), QPoint(m.right() - 1, m.top() + 1) };
        for (int i = 0; i < 2 * int(std::size(points)); ++i) {
            const QPoint target = points[i / 2];
            const bool viaThread = i % 2;
            SetCursorPos(original.x, original.y);
            if (viaThread)
                thread.post([target](InputInjector &other) { other.move(target.x(), target.y()); }, true);
            else
                injector.move(target.x(), target.y());
            Sleep(30);
            POINT now = {};
            GetCursorPos(&now);
            const QPoint got(now.x - desktop.x(), now.y - desktop.y());
            const bool ok = got == target;
            failures += !ok;
            std::printf("%s  asked (%d,%d)  got (%d,%d)%s\n", ok ? "ok  " : "FAIL", target.x(), target.y(), got.x(), got.y(),
                        viaThread ? "  through InjectorThread" : "");
        }
    }

    SetCursorPos(original.x, original.y);

    // Low-level hooks are called through the message loop of the thread that installed them.
    const DWORD hookThread = GetCurrentThreadId();
    const HHOOK hook = SetWindowsHookEx(WH_KEYBOARD_LL, keyHook, GetModuleHandle(nullptr), 0);
    if (!hook) {
        std::printf("FAIL  could not install the keyboard hook\n");
        return failures + 1;
    }
    std::thread keys([&] {
        failures += checkKeys();
        PostThreadMessage(hookThread, WM_QUIT, 0, 0);
    });
    MSG message;
    while (GetMessage(&message, nullptr, 0, 0) > 0) {
    }
    keys.join();
    UnhookWindowsHookEx(hook);

    std::printf("%d failure(s)\n", failures);
    return failures;
}
