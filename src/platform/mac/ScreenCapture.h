#pragma once

#include "CfPtr.h"

#include <CoreGraphics/CoreGraphics.h>
#include <CoreVideo/CoreVideo.h>
#include <IOKit/pwr_mgt/IOPMLib.h>

#include <QElapsedTimer>
#include <QImage>
#include <QPoint>
#include <QRect>

#include <memory>

// Pictures of this Mac's main display, taken by ScreenCaptureKit as the display changes, also of the lock
// screen. They have the size and the format that the VideoEncoder takes. For one thread, which next()
// may block.
class ScreenCapture
{
public:
    enum class Result {
        Picture,   // the screen has changed: see picture()
        Unchanged, // nothing new in the given time
        Protected, // the lock screen is up, and cannot be captured
        NoDisplay, // no display is on
        Failed,    // there is one, but it cannot be captured, or the user has not allowed it
    };

    struct Cursor
    {
        bool visible = false;
        QPoint hotSpot;
        QImage image; // ARGB32; null while its look is not known
    };

    ScreenCapture();
    ~ScreenCapture();

    // Waits for the next change. After the last three, just call it again later.
    Result next(int timeoutMs);

    // Null while there is none. Stays the same until next() returns another one.
    CVPixelBufferRef picture() const { return m_picture.get(); }
    // Counts up, from 1, whenever the size may be another one.
    int generation() const { return m_generation; }
    QRect screen() const { return m_screen; } // the main display, relative to the desktop's top-left
    quint64 presentedAt() const { return m_presentedAt; } // when macOS showed it, in ticks of mach_absolute_time()

    const Cursor &cursor() const { return m_cursor; }
    bool takeCursorChange(); // true once after the cursor changed its look

private:
    struct Stream;

    Result open();
    void close();
    void keepAwake();
    void readCursor();

    std::shared_ptr<Stream> m_stream; // shared with ScreenCaptureKit's threads
    CGDirectDisplayID m_display = kCGNullDirectDisplay;
    QSize m_pixels; // of the display
    CfPtr<CVPixelBufferRef> m_picture;
    int m_generation = 0;
    QRect m_screen;
    quint64 m_presentedAt = 0;
    Cursor m_cursor;
    bool m_cursorChanged = false;
    QElapsedTimer m_sinceCursor;
    QElapsedTimer m_sinceOpen;
    QElapsedTimer m_sinceAwake;
    IOPMAssertionID m_activity = kIOPMNullAssertionID;
};
