#pragma once

#include <string>

// Keeps a thread on the desktop that has the screen and the input: the user's own, or the secure
// one that a UAC prompt and the lock screen appear on. Only SYSTEM may enter the secure one.
//
// Not for threads that own a window or a hook, which includes every thread with a Qt event loop:
// Windows does not let those change desktops.
class InputDesktop
{
public:
    InputDesktop() = default;
    ~InputDesktop(); // on that same thread
    InputDesktop(const InputDesktop &) = delete;
    InputDesktop &operator=(const InputDesktop &) = delete;

    // Moves the calling thread to the current input desktop if it is elsewhere. Always call it
    // from the same thread. False when this program may not go there.
    bool follow();

private:
    void *m_original = nullptr; // HDESK the thread started on
    void *m_desktop = nullptr;  // HDESK, once follow() has moved the thread
    std::wstring m_name;
};
