#pragma once

#include "InputDesktop.h"

#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <QImage>
#include <QPoint>
#include <QRect>

#include <vector>

// Pictures of this PC's main display, taken by Windows' Desktop Duplication as the display changes.
// Everything happens on the calling thread, which must be the same one every time and must not own
// a window (see InputDesktop).
class ScreenCapture
{
public:
    enum class Result {
        Picture,   // the screen has changed: see picture()
        Unchanged, // nothing new in the given time
        Protected, // a UAC prompt or the lock screen is up, which only the service may see
        NoDisplay, // no display is on
        Failed,    // there is one, but it cannot be captured
    };

    struct Cursor
    {
        bool visible = false;
        QPoint hotSpot;
        QImage image; // ARGB32; null while Windows has not told its look
    };

    // Waits for the next change. After the last three, just call it again later.
    Result next(int timeoutMs);

    // Null while there is none. Stays the same until next() returns another one.
    ID3D11Texture2D *picture() const { return m_picture.Get(); }
    ID3D11Device *device() const { return m_device.Get(); }
    // Counts up, from 1, whenever the device, the size or the rotation may be another one.
    int generation() const { return m_generation; }
    int rotation() const { return m_rotation; } // clockwise quarter turns the picture still needs
    QRect screen() const { return m_screen; }   // the main display, relative to the desktop's top-left
    quint64 presentedAt() const { return m_presentedAt; } // when Windows showed it, in QPC ticks

    const Cursor &cursor() const { return m_cursor; }
    bool takeCursorChange(); // true once after the cursor changed its look

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    Result open();
    void close();
    void readCursor(const DXGI_OUTDUPL_FRAME_INFO &info);

    InputDesktop m_desktop;
    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext> m_context;
    ComPtr<IDXGIOutputDuplication> m_duplication;
    ComPtr<ID3D11Texture2D> m_picture;
    int m_generation = 0;
    int m_rotation = 0;
    QRect m_screen;
    quint64 m_presentedAt = 0;
    Cursor m_cursor;
    bool m_pointerVisible = false; // as Windows reports it
    bool m_cursorChanged = false;
    std::vector<BYTE> m_shape;
};
