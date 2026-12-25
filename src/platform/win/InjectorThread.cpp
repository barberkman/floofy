#include "InjectorThread.h"

#include "InputDesktop.h"
#include "core/Clock.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {
constexpr quint64 kMoveCheckUs = 50 * 1000;
}

InjectorThread::InjectorThread()
    : m_thread([this] { run(); })
{
}

InjectorThread::~InjectorThread()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_one();
    m_thread.join();
}

void InjectorThread::post(Task task, bool move)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_tasks.push_back({ std::move(task), move });
    }
    m_wake.notify_one();
}

void InjectorThread::run()
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    InputDesktop desktop;
    InputInjector injector;
    quint64 checkedAt = 0;
    std::vector<Entry> tasks;
    while (true) {
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || !m_tasks.empty(); });
            if (m_tasks.empty())
                return;
            tasks.swap(m_tasks);
        }
        for (const Entry &entry : tasks) {
            // Windows may silently ignore input sent from a desktop that is not the current one,
            // so look before every click and key. A lost move is made up for by the next one.
            const quint64 now = floofy::nowUs();
            if (!entry.move || now - checkedAt > kMoveCheckUs) {
                desktop.follow();
                checkedAt = now;
            }
            entry.task(injector);
        }
        tasks.clear();
    }
}
