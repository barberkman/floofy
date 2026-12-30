#pragma once

#include <CoreFoundation/CoreFoundation.h>

#include <utility>

// Owns an object of Core Foundation or a library like it, and releases it in the end.
template <class T> class CfPtr
{
public:
    CfPtr() = default;
    explicit CfPtr(T created) : m_object(created) {} // takes it over
    CfPtr(const CfPtr &other) : m_object(other.m_object) { retain(); }
    CfPtr(CfPtr &&other) noexcept : m_object(std::exchange(other.m_object, nullptr)) {}
    CfPtr &operator=(CfPtr other) noexcept
    {
        std::swap(m_object, other.m_object);
        return *this;
    }
    ~CfPtr()
    {
        if (m_object)
            CFRelease(m_object);
    }

    // One that belongs to someone else, too.
    static CfPtr shared(T object)
    {
        CfPtr pointer(object);
        pointer.retain();
        return pointer;
    }

    T get() const { return m_object; }
    explicit operator bool() const { return m_object != nullptr; }
    void reset() { *this = CfPtr(); }
    // For functions that hand out a new object through a pointer.
    T *out()
    {
        reset();
        return &m_object;
    }

private:
    void retain()
    {
        if (m_object)
            CFRetain(m_object);
    }

    T m_object = nullptr;
};
