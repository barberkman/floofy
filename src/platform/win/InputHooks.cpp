#include "platform/InputHooks.h"

#include "core/Protocol.h"
#include "platform/InputCapture.h"

#include <atomic>
#include <future>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace floofy;

namespace {

InputCapture *s_capture = nullptr; // the hook callbacks have no user-data argument
std::atomic<bool> s_warping{ false }; // our own SetCursorPos is in progress

constexpr UINT kInstallHooks = WM_APP + 1;
constexpr UINT kRemoveHooks = WM_APP + 2;

} // namespace

struct InputHooks::Private
{
    std::thread thread;
    DWORD threadId = 0;

    static void run();

    static LRESULT CALLBACK mouseProc(int code, WPARAM wParam, LPARAM lParam)
    {
        const auto *info = reinterpret_cast<const MSLLHOOKSTRUCT *>(lParam);
        // Only real, physical input is ours: not what other programs inject, and not the
        // cursor jumps we make ourselves.
        if (code != HC_ACTION || !s_capture || (info->flags & LLMHF_INJECTED) || s_warping)
            return CallNextHookEx(nullptr, code, wParam, lParam);

        const bool swallow = s_capture->handle([&](SwitchLogic &logic) {
            switch (wParam) {
            case WM_MOUSEMOVE: return logic.mouseMove(QPoint(info->pt.x, info->pt.y), cursor());
            case WM_LBUTTONDOWN: return logic.mouseButton(Button::Left, true);
            case WM_LBUTTONUP: return logic.mouseButton(Button::Left, false);
            case WM_RBUTTONDOWN: return logic.mouseButton(Button::Right, true);
            case WM_RBUTTONUP: return logic.mouseButton(Button::Right, false);
            case WM_MBUTTONDOWN: return logic.mouseButton(Button::Middle, true);
            case WM_MBUTTONUP: return logic.mouseButton(Button::Middle, false);
            case WM_XBUTTONDOWN:
            case WM_XBUTTONUP:
                return logic.mouseButton(HIWORD(info->mouseData) == XBUTTON1 ? Button::X1 : Button::X2,
                                         wParam == WM_XBUTTONDOWN);
            case WM_MOUSEWHEEL: return logic.mouseWheel(qint16(HIWORD(info->mouseData)), false);
            case WM_MOUSEHWHEEL: return logic.mouseWheel(qint16(HIWORD(info->mouseData)), true);
            default: return Decision();
            }
        });
        return swallow ? 1 : CallNextHookEx(nullptr, code, wParam, lParam);
    }

    static LRESULT CALLBACK keyboardProc(int code, WPARAM wParam, LPARAM lParam)
    {
        const auto *info = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lParam);
        if (code != HC_ACTION || !s_capture || (info->flags & LLKHF_INJECTED))
            return CallNextHookEx(nullptr, code, wParam, lParam);

        const bool swallow = s_capture->handle([&](SwitchLogic &logic) {
            return logic.key(info->vkCode, info->scanCode, info->flags & LLKHF_EXTENDED, !(info->flags & LLKHF_UP));
        });
        return swallow ? 1 : CallNextHookEx(nullptr, code, wParam, lParam);
    }

    // The lock screen or a UAC prompt came up or went away. The hooks see nothing there, so keys
    // held on the way in may have been released unnoticed: Win+L would leave Win held forever.
    static void CALLBACK desktopSwitched(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
    {
        s_capture->resetInput();
    }
};

InputHooks::InputHooks(InputCapture *capture)
    : d(std::make_unique<Private>())
{
    s_capture = capture;
    // Wait until the thread can receive messages, so the first install request is not lost.
    std::promise<void> ready;
    d->thread = std::thread([this, &ready] {
        d->threadId = GetCurrentThreadId();
        MSG message;
        PeekMessage(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // creates the message queue
        ready.set_value();
        Private::run();
    });
    ready.get_future().wait();
}

InputHooks::~InputHooks()
{
    PostThreadMessage(d->threadId, WM_QUIT, 0, 0);
    d->thread.join();
    s_capture = nullptr;
}

void InputHooks::Private::run()
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HHOOK mouseHook = nullptr;
    HHOOK keyboardHook = nullptr;
    const auto remove = [&] {
        if (mouseHook)
            UnhookWindowsHookEx(mouseHook);
        if (keyboardHook)
            UnhookWindowsHookEx(keyboardHook);
        mouseHook = keyboardHook = nullptr;
    };

    const HWINEVENTHOOK desktopHook = SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
                                                      desktopSwitched, 0, 0, WINEVENT_OUTOFCONTEXT);

    // The hook callbacks are delivered through this loop.
    MSG message;
    while (GetMessage(&message, nullptr, 0, 0) > 0) {
        if (message.message == kInstallHooks && !mouseHook) {
            const HINSTANCE module = GetModuleHandle(nullptr);
            mouseHook = SetWindowsHookEx(WH_MOUSE_LL, mouseProc, module, 0);
            keyboardHook = SetWindowsHookEx(WH_KEYBOARD_LL, keyboardProc, module, 0);
        } else if (message.message == kRemoveHooks) {
            remove();
        }
    }
    remove();
    UnhookWinEvent(desktopHook);
}

void InputHooks::install()
{
    PostThreadMessage(d->threadId, kInstallHooks, 0, 0);
}

void InputHooks::remove()
{
    PostThreadMessage(d->threadId, kRemoveHooks, 0, 0);
}

void InputHooks::warp(const QPoint &to, bool)
{
    s_warping = true;
    SetCursorPos(to.x(), to.y());
    s_warping = false;
}

// Swallowing its moves is all it takes to keep the cursor where it is.
void InputHooks::setAway(bool)
{
}

QPoint InputHooks::cursor()
{
    POINT point = {};
    GetCursorPos(&point);
    return QPoint(point.x, point.y);
}
