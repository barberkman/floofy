#include "VirtualDisplay.h"

using floofy::ViewRequest;

VirtualDisplay::VirtualDisplay(QObject *parent)
    : QObject(parent)
{
}

VirtualDisplay::~VirtualDisplay()
{
    if (!m_thread.joinable())
        return;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_one();
    m_thread.join();
}

void VirtualDisplay::show(const ViewRequest &view)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_wanted = view;
        m_hideAt.reset();
        m_changed = true;
    }
    if (!m_thread.joinable())
        m_thread = std::thread([this] { run(); });
    m_wake.notify_one();
}

void VirtualDisplay::hide(int afterMs)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (afterMs > 0) {
            if (!m_wanted)
                return;
            m_hideAt = Clock::now() + std::chrono::milliseconds(afterMs);
        } else {
            m_wanted.reset();
            m_hideAt.reset();
            m_changed = true;
        }
    }
    if (!m_thread.joinable())
        m_thread = std::thread([this] { run(); });
    m_wake.notify_one();
}
