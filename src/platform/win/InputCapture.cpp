#include "InputCapture.h"

#include "core/Protocol.h"

#include <future>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace floofy;

namespace {

InputCapture *s_instance = nullptr; // the hook callbacks have no user-data argument

constexpr UINT kInstallHooks = WM_APP + 1;
constexpr UINT kRemoveHooks = WM_APP + 2;

QPoint cursorPosition()
{
    POINT point = {};
    GetCursorPos(&point);
    return QPoint(point.x, point.y);
}

} // namespace

struct InputCapture::Platform
{
    static LRESULT CALLBACK mouseProc(int code, WPARAM wParam, LPARAM lParam)
    {
        InputCapture *self = s_instance;
        const auto *info = reinterpret_cast<const MSLLHOOKSTRUCT *>(lParam);
        // Only real, physical input is ours: not what other programs inject, and not the
        // cursor jumps we make ourselves.
        if (code != HC_ACTION || !self || (info->flags & LLMHF_INJECTED) || self->m_warping)
            return CallNextHookEx(nullptr, code, wParam, lParam);

        Decision decision;
        int before = 0;
        {
            std::lock_guard<std::mutex> lock(self->m_mutex);
            SwitchLogic &logic = self->m_logic;
            before = logic.active();
            switch (wParam) {
            case WM_MOUSEMOVE:
                decision = logic.mouseMove(QPoint(info->pt.x, info->pt.y), cursorPosition());
                break;
            case WM_LBUTTONDOWN: decision = logic.mouseButton(Button::Left, true); break;
            case WM_LBUTTONUP: decision = logic.mouseButton(Button::Left, false); break;
            case WM_RBUTTONDOWN: decision = logic.mouseButton(Button::Right, true); break;
            case WM_RBUTTONUP: decision = logic.mouseButton(Button::Right, false); break;
            case WM_MBUTTONDOWN: decision = logic.mouseButton(Button::Middle, true); break;
            case WM_MBUTTONUP: decision = logic.mouseButton(Button::Middle, false); break;
            case WM_XBUTTONDOWN:
            case WM_XBUTTONUP:
                decision = logic.mouseButton(HIWORD(info->mouseData) == XBUTTON1 ? Button::X1 : Button::X2,
                                             wParam == WM_XBUTTONDOWN);
                break;
            case WM_MOUSEWHEEL: decision = logic.mouseWheel(qint16(HIWORD(info->mouseData)), false); break;
            case WM_MOUSEHWHEEL: decision = logic.mouseWheel(qint16(HIWORD(info->mouseData)), true); break;
            default: break;
            }
        }
        self->finish(decision, before);
        return decision.swallow ? 1 : CallNextHookEx(nullptr, code, wParam, lParam);
    }

    static LRESULT CALLBACK keyboardProc(int code, WPARAM wParam, LPARAM lParam)
    {
        InputCapture *self = s_instance;
        const auto *info = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lParam);
        if (code != HC_ACTION || !self || (info->flags & LLKHF_INJECTED))
            return CallNextHookEx(nullptr, code, wParam, lParam);

        Decision decision;
        int before = 0;
        {
            std::lock_guard<std::mutex> lock(self->m_mutex);
            before = self->m_logic.active();
            decision = self->m_logic.key(info->vkCode, info->scanCode, info->flags & LLKHF_EXTENDED,
                                         !(info->flags & LLKHF_UP));
        }
        self->finish(decision, before);
        return decision.swallow ? 1 : CallNextHookEx(nullptr, code, wParam, lParam);
    }

    // The lock screen or a UAC prompt came up or went away. The hooks see nothing there, so keys
    // held on the way in may have been released unnoticed: Win+L would leave Win held forever.
    static void CALLBACK desktopSwitched(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
    {
        std::lock_guard<std::mutex> lock(s_instance->m_mutex);
        s_instance->m_logic.resetInput();
    }
};

InputCapture::InputCapture(OutQueue *queue, std::function<void()> wake, QObject *parent)
    : QObject(parent)
    , m_queue(queue)
    , m_wake(std::move(wake))
    , m_logic([this](const OutEvent &event) {
        if (m_queue->push(event))
            m_wake();
    })
{
    s_instance = this;
    // Wait until the thread can receive messages, so the first install request is not lost.
    std::promise<void> ready;
    m_thread = std::thread([this, &ready] {
        m_threadId = GetCurrentThreadId();
        MSG message;
        PeekMessage(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // creates the message queue
        ready.set_value();
        run();
    });
    ready.get_future().wait();
}

InputCapture::~InputCapture()
{
    PostThreadMessage(m_threadId, WM_QUIT, 0, 0);
    m_thread.join();
    s_instance = nullptr;
}

void InputCapture::run()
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
                                                      Platform::desktopSwitched, 0, 0, WINEVENT_OUTOFCONTEXT);

    // The hook callbacks are delivered through this loop.
    MSG message;
    while (GetMessage(&message, nullptr, 0, 0) > 0) {
        if (message.message == kInstallHooks && !mouseHook) {
            const HINSTANCE module = GetModuleHandle(nullptr);
            mouseHook = SetWindowsHookEx(WH_MOUSE_LL, Platform::mouseProc, module, 0);
            keyboardHook = SetWindowsHookEx(WH_KEYBOARD_LL, Platform::keyboardProc, module, 0);
        } else if (message.message == kRemoveHooks) {
            remove();
        }
    }
    remove();
    UnhookWinEvent(desktopHook);
}

void InputCapture::finish(const Decision &decision, int before)
{
    if (decision.warp) {
        m_warping = true;
        SetCursorPos(decision.warpTo.x(), decision.warpTo.y());
        m_warping = false;
    }
    int after = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        after = m_logic.active();
    }
    if (after != before)
        emit activeChanged(after);
    if (decision.switchMonitor)
        emit monitorShortcut();
}

void InputCapture::setLayout(const Layout &layout)
{
    Decision decision;
    int before = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        before = m_logic.active();
        decision = m_logic.setLayout(layout);
    }
    finish(decision, before);
}

void InputCapture::setShortcut(const Shortcut &shortcut)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logic.setShortcut(shortcut);
}

void InputCapture::setRemote(int slaveId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logic.setRemote(slaveId);
}

void InputCapture::showSlave(int slaveId)
{
    Decision decision;
    int before = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        before = m_logic.active();
        decision = m_logic.show(slaveId, cursorPosition());
    }
    finish(decision, before);
}

void InputCapture::setConnected(int slaveId, bool connected)
{
    Decision decision;
    int before = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        before = m_logic.active();
        const bool hadAny = !m_connected.isEmpty();
        if (connected)
            m_connected.insert(slaveId);
        else
            m_connected.remove(slaveId);
        decision = m_logic.setConnected(slaveId, connected);
        // The hooks cost every mouse move a round trip to this process, so they are only
        // installed while there is a slave to hand input to.
        if (!hadAny && !m_connected.isEmpty()) {
            m_logic.resetInput();
            PostThreadMessage(m_threadId, kInstallHooks, 0, 0);
        } else if (hadAny && m_connected.isEmpty()) {
            PostThreadMessage(m_threadId, kRemoveHooks, 0, 0);
        }
    }
    finish(decision, before);
}
