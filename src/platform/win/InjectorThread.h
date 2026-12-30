#pragma once

#include "platform/InputInjector.h"

#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// Runs an InputInjector on a thread that follows the input desktop, so the master's input also
// reaches UAC prompts and the lock screen. Used by the service's helper, which runs as SYSTEM.
class InjectorThread
{
public:
    using Task = std::function<void(InputInjector &)>;

    InjectorThread();
    ~InjectorThread(); // finishes what was posted

    // Tasks run in the order they were posted. move: just a mouse move, one of many.
    void post(Task task, bool move = false);

private:
    struct Entry { Task task; bool move; };

    void run();

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::vector<Entry> m_tasks;
    bool m_stop = false;
    std::thread m_thread;
};
