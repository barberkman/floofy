#include "ScreenCapture.h"

#include "platform/Screens.h"
#include "VideoConverter.h"

using Microsoft::WRL::ComPtr;

namespace {

// The adapter and output of the main display, which Windows puts at 0,0.
bool findMainDisplay(ComPtr<IDXGIAdapter1> &adapter, ComPtr<IDXGIOutput1> &output, DXGI_OUTPUT_DESC &desc)
{
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return false;
    for (UINT a = 0; SUCCEEDED(factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf())); ++a) {
        ComPtr<IDXGIOutput> candidate;
        for (UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, candidate.ReleaseAndGetAddressOf())); ++o) {
            if (SUCCEEDED(candidate->GetDesc(&desc)) && desc.AttachedToDesktop && desc.DesktopCoordinates.left == 0
                && desc.DesktopCoordinates.top == 0)
                return SUCCEEDED(candidate.As(&output));
        }
    }
    return false;
}

// The cursor's shape as Windows describes it, in one of three formats. Some cursors, such as the
// text beam, invert the screen behind them. A picture cannot, so those parts become black with a
// white edge, which shows on any background.
QImage cursorImage(const DXGI_OUTDUPL_POINTER_SHAPE_INFO &info, const std::vector<BYTE> &shape)
{
    constexpr QRgb kBlack = 0xFF000000, kWhite = 0xFFFFFFFF;
    const int width = int(info.Width);
    const bool monochrome = info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME;
    const int height = int(monochrome ? info.Height / 2 : info.Height); // two masks, one above the other
    QImage image(width, height, QImage::Format_ARGB32);
    std::vector<QPoint> inverted;
    for (int y = 0; y < height; ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        const BYTE *row = shape.data() + size_t(y) * info.Pitch;
        for (int x = 0; x < width; ++x) {
            bool inverts = false;
            if (monochrome) {
                const BYTE bit = BYTE(0x80 >> (x % 8));
                const bool keep = row[x / 8] & bit;
                const bool flip = row[size_t(height) * info.Pitch + x / 8] & bit;
                inverts = keep && flip;
                line[x] = keep ? 0 : flip ? kWhite : kBlack;
            } else {
                const QRgb pixel = reinterpret_cast<const QRgb *>(row)[x];
                if (info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR) {
                    line[x] = pixel;
                } else { // masked colour: alpha 0 replaces the screen's pixel, 255 inverts it
                    inverts = qAlpha(pixel) != 0 && (pixel & 0xFFFFFF) != 0;
                    line[x] = qAlpha(pixel) == 0 ? (pixel | 0xFF000000) : 0;
                }
            }
            if (inverts) {
                line[x] = kBlack;
                inverted.emplace_back(x, y);
            }
        }
    }
    for (const QPoint &point : inverted) {
        for (const QPoint &next : { point + QPoint(1, 0), point - QPoint(1, 0), point + QPoint(0, 1), point - QPoint(0, 1) }) {
            if (image.valid(next) && qAlpha(image.pixel(next)) == 0)
                image.setPixel(next, kWhite);
        }
    }
    return image;
}

} // namespace

ScreenCapture::Result ScreenCapture::open()
{
    // While a UAC prompt or the lock screen is up, only SYSTEM can follow it there.
    if (!m_desktop.follow())
        return Result::Protected;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput1> output;
    DXGI_OUTPUT_DESC desc = {};
    if (!findMainDisplay(adapter, output, desc))
        return Result::NoDisplay;
    m_device = D3D::createDevice(adapter.Get());
    if (!m_device)
        return Result::Failed;
    m_device->GetImmediateContext(m_context.ReleaseAndGetAddressOf());
    const HRESULT result = output->DuplicateOutput(m_device.Get(), m_duplication.ReleaseAndGetAddressOf());
    if (result == E_ACCESSDENIED)
        return Result::Protected;
    if (FAILED(result))
        return Result::Failed;

    DXGI_OUTDUPL_DESC duplication = {};
    m_duplication->GetDesc(&duplication);
    m_rotation = duplication.Rotation > DXGI_MODE_ROTATION_IDENTITY ? int(duplication.Rotation) - 1 : 0;
    const RECT &r = desc.DesktopCoordinates;
    m_screen = QRect(-Screens::desktop().topLeft(), QSize(r.right - r.left, r.bottom - r.top));
    ++m_generation;
    return Result::Unchanged;
}

void ScreenCapture::close()
{
    m_duplication.Reset();
    m_picture.Reset();
    m_context.Reset();
    m_device.Reset();
}

ScreenCapture::Result ScreenCapture::next(int timeoutMs)
{
    if (!m_duplication) {
        const Result opened = open();
        if (opened != Result::Unchanged) {
            close();
            return opened;
        }
    }

    DXGI_OUTDUPL_FRAME_INFO info = {};
    ComPtr<IDXGIResource> resource;
    const HRESULT result = m_duplication->AcquireNextFrame(UINT(timeoutMs), &info, &resource);
    if (result == DXGI_ERROR_WAIT_TIMEOUT)
        return Result::Unchanged;
    if (FAILED(result)) {
        // The usual reasons: another desktop or another display mode. Open again next time.
        close();
        return Result::Unchanged;
    }

    readCursor(info);
    // Without a present time only the cursor moved, and that is not part of the picture.
    bool changed = info.LastPresentTime.QuadPart != 0 || !m_picture;
    if (changed) {
        ComPtr<ID3D11Texture2D> screen;
        resource.As(&screen);
        if (!m_picture) {
            D3D11_TEXTURE2D_DESC desc = {};
            screen->GetDesc(&desc);
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET; // what a video processor's input needs
            desc.CPUAccessFlags = 0;
            desc.MiscFlags = 0;
            m_device->CreateTexture2D(&desc, nullptr, &m_picture);
        }
        if (m_picture)
            m_context->CopyResource(m_picture.Get(), screen.Get());
        changed = m_picture != nullptr;
        m_presentedAt = quint64(info.LastPresentTime.QuadPart);
    }
    m_duplication->ReleaseFrame();
    return changed ? Result::Picture : Result::Unchanged;
}

void ScreenCapture::readCursor(const DXGI_OUTDUPL_FRAME_INFO &info)
{
    if (info.LastMouseUpdateTime.QuadPart != 0)
        m_pointerVisible = info.PointerPosition.Visible;
    // Without a mouse of its own a PC hides the cursor, but the master's user needs to see it.
    const bool visible = m_pointerVisible || !GetSystemMetrics(SM_MOUSEPRESENT);
    if (visible != m_cursor.visible) {
        m_cursor.visible = visible;
        m_cursorChanged = true;
    }
    if (info.PointerShapeBufferSize == 0)
        return;
    m_shape.resize(info.PointerShapeBufferSize);
    UINT needed = 0;
    DXGI_OUTDUPL_POINTER_SHAPE_INFO shape = {};
    if (FAILED(m_duplication->GetFramePointerShape(UINT(m_shape.size()), m_shape.data(), &needed, &shape)))
        return;
    m_cursor.image = cursorImage(shape, m_shape);
    m_cursor.hotSpot = QPoint(shape.HotSpot.x, shape.HotSpot.y);
    m_cursorChanged = true;
}

bool ScreenCapture::takeCursorChange()
{
    const bool changed = m_cursorChanged;
    m_cursorChanged = false;
    return changed;
}
