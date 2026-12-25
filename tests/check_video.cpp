// Manual check, not part of ctest because it needs a screen and draws on it for some seconds: how
// long does a change on the screen take to become a decoded picture, and does the picture still
// look the same?
//
//   cmake --build --preset release --target check_video
//   build\Release\check_video.exe [seconds] [folder]        (Qt's bin folder on PATH)

#include "platform/win/ScreenCapture.h"
#include "platform/win/VideoDecoder.h"
#include "platform/win/VideoEncoder.h"

#include <QImage>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>

using Microsoft::WRL::ComPtr;

namespace {

const QRect kWindow(200, 200, 1280, 720);

double ms(quint64 from, quint64 to)
{
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    return double(qint64(to - from)) * 1000.0 / double(frequency.QuadPart);
}

quint64 now()
{
    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    return quint64(ticks.QuadPart);
}

// Something that changes with every picture Windows shows: moving bars and running text.
void animate(std::atomic<bool> &stop)
{
    const HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"check_video",
                                        WS_POPUP | WS_VISIBLE, kWindow.x(), kWindow.y(), kWindow.width(), kWindow.height(), nullptr, nullptr, nullptr, nullptr);
    const HDC dc = GetDC(window);
    for (int frame = 0; !stop; ++frame) {
        MSG message;
        while (PeekMessage(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessage(&message);
        for (int i = 0; i < 16; ++i) {
            const RECT bar = { i * 80, 0, i * 80 + 80, 360 };
            const HBRUSH brush = CreateSolidBrush(RGB((i * 16 + frame * 3) & 255, (i * 40 + frame) & 255, (255 - i * 16 + frame * 2) & 255));
            FillRect(dc, &bar, brush);
            DeleteObject(brush);
        }
        for (int line = 0; line < 20; ++line) {
            char text[160];
            const int length = std::snprintf(text, sizeof(text), "frame %d  line %d  The quick brown fox jumps over the lazy dog 0123456789  %d",
                                             frame, line + frame / 6, (frame + line) * 7919);
            TextOutA(dc, 0, 360 + line * 18, text, length);
        }
        GdiFlush();
        DwmFlush(); // until the next picture
    }
    ReleaseDC(window, dc);
    DestroyWindow(window);
}

// Waits until the graphics card has done everything it was given.
void finish(ID3D11Device *device)
{
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    const D3D11_QUERY_DESC desc = { D3D11_QUERY_EVENT };
    ComPtr<ID3D11Query> query;
    device->CreateQuery(&desc, &query);
    context->End(query.Get());
    while (context->GetData(query.Get(), nullptr, 0, 0) == S_FALSE)
        YieldProcessor();
}

QImage readBack(ID3D11Device *device, ID3D11Texture2D *texture)
{
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    D3D11_TEXTURE2D_DESC desc = {};
    texture->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    device->CreateTexture2D(&desc, nullptr, &staging);
    ComPtr<IDXGIKeyedMutex> mutex;
    texture->QueryInterface(IID_PPV_ARGS(&mutex));
    if (mutex)
        mutex->AcquireSync(0, INFINITE);
    context->CopyResource(staging.Get(), texture);
    if (mutex)
        mutex->ReleaseSync(0);
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    const QImage image = QImage(static_cast<const uchar *>(mapped.pData), int(desc.Width), int(desc.Height), int(mapped.RowPitch),
                                desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ? QImage::Format_RGBX8888 : QImage::Format_RGB32)
                             .convertToFormat(QImage::Format_RGB32).copy();
    context->Unmap(staging.Get(), 0);
    return image;
}

struct Series
{
    std::vector<double> values;
    void print(const char *name)
    {
        if (values.empty())
            return;
        std::sort(values.begin(), values.end());
        std::printf("  %-30s median %6.2f ms   95%% %6.2f ms   worst %6.2f ms\n", name, values[values.size() / 2],
                    values[values.size() * 95 / 100], values.back());
    }
};

double likeness(const QImage &original, const QImage &copy)
{
    double squares = 0;
    for (int y = 0; y < original.height(); ++y) {
        const auto *a = reinterpret_cast<const QRgb *>(original.constScanLine(y));
        const auto *b = reinterpret_cast<const QRgb *>(copy.constScanLine(y));
        for (int x = 0; x < original.width(); ++x) {
            const int red = qRed(a[x]) - qRed(b[x]), green = qGreen(a[x]) - qGreen(b[x]), blue = qBlue(a[x]) - qBlue(b[x]);
            squares += red * red + green * green + blue * blue;
        }
    }
    const double mean = squares / 3 / original.width() / original.height();
    return mean > 0 ? 10 * std::log10(255.0 * 255.0 / mean) : 99;
}

// The captured picture turned into the codec's format and back, without the codec: that alone
// costs some sharpness of colour.
QImage throughNv12(const ScreenCapture &capture)
{
    const QSize size = capture.screen().size();
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = UINT(size.width());
    desc.Height = UINT(size.height());
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    desc.Format = DXGI_FORMAT_NV12;
    ComPtr<ID3D11Texture2D> nv12, back;
    capture.device()->CreateTexture2D(&desc, nullptr, &nv12);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    capture.device()->CreateTexture2D(&desc, nullptr, &back);
    VideoConverter converter;
    if (!nv12 || !back || !converter.open(capture.device(), size, size) || !converter.convert(capture.picture(), 0, nv12.Get())
        || !converter.convert(nv12.Get(), 0, back.Get()))
        return QImage(kWindow.size(), QImage::Format_RGB32);
    return readBack(capture.device(), back.Get()).copy(kWindow);
}

int check(bool hardware, int seconds, const char *saveTo)
{
    ScreenCapture capture;
    VideoEncoder encoder;
    VideoDecoder decoder;
    Series captured, encoded, decoded, total;
    qint64 bytes = 0;
    int pictures = 0, failures = 0, late = 0;
    quint64 start = 0;

    const auto send = [&](bool key) {
        QList<VideoEncoder::Frame> frames;
        const quint64 before = now();
        if (!encoder.encode(capture.picture(), key, frames))
            return false;
        const quint64 after = now();
        encoded.values.push_back(ms(before, after));
        late += frames.size() != 1;
        for (const VideoEncoder::Frame &frame : frames) {
            bytes += frame.data.size();
            int count = 0;
            if (!decoder.decode(frame.data, count))
                return false;
            finish(decoder.device());
            pictures += count;
        }
        decoded.values.push_back(ms(after, now()));
        return true;
    };

    // Until the animation is up, and long enough for the encoders to settle.
    while (start == 0 || ms(start, now()) < seconds * 1000.0) {
        const ScreenCapture::Result result = capture.next(100);
        if (result == ScreenCapture::Result::Unchanged)
            continue;
        if (result != ScreenCapture::Result::Picture) {
            std::printf("The screen cannot be captured now (%s)\n", result == ScreenCapture::Result::Protected ? "protected"
                        : result == ScreenCapture::Result::NoDisplay ? "no display" : "failed");
            return 1;
        }
        const quint64 acquired = now();
        const bool first = !encoder.isOpen();
        if (first) {
            D3D11_TEXTURE2D_DESC desc = {};
            capture.picture()->GetDesc(&desc);
            if (!encoder.open(capture.device(), QSize(int(desc.Width), int(desc.Height)), capture.screen().size(), capture.rotation(), hardware)
                || !decoder.open(D3D::adapterOf(capture.device()))) {
                std::printf("FAIL  could not open the %s encoder or the decoder\n", hardware ? "hardware" : "software");
                return 1;
            }
            std::printf("%s encoder, %dx%d\n", encoder.isHardware() ? "Hardware" : "Software", encoder.size().width(), encoder.size().height());
            if (encoder.isHardware() != hardware) {
                std::printf("FAIL  there is no hardware encoder for this graphics card\n");
                ++failures;
            }
        }
        if (!send(first)) {
            std::printf("FAIL  a frame was lost\n");
            return failures + 1;
        }
        if (first) {
            start = now(); // opening everything does not count
            bytes = pictures = late = 0;
            encoded.values.clear();
            decoded.values.clear();
        } else {
            captured.values.push_back(ms(capture.presentedAt(), acquired));
            total.values.push_back(ms(capture.presentedAt(), now()));
        }
    }
    const double elapsed = ms(start, now()) / 1000;
    std::printf("  %.1f pictures/s, %.1f Mbit/s, %d not answered one for one\n", pictures / elapsed, double(bytes) * 8 / 1e6 / elapsed, late);
    captured.print("shown to captured");
    encoded.print("encode");
    decoded.print("decode");
    total.print("shown to decoded");

    // The last picture a few more times, as after motion stops, then compared with the original.
    for (int i = 0; i < 5; ++i)
        send(false);
    const QImage original = readBack(capture.device(), capture.picture()).copy(kWindow);
    const QImage result = readBack(decoder.device(), decoder.picture()).copy(kWindow);
    if (capture.rotation() == 0 && encoder.size() == capture.screen().size()) {
        const double psnr = likeness(original, result);
        const bool ok = psnr > 30;
        failures += !ok;
        std::printf("%s  likeness %.1f dB; without compression it would be %.1f dB\n", ok ? "ok  " : "FAIL", psnr,
                    likeness(original, throughNv12(capture)));
        if (saveTo) {
            const QString name = QString::fromLocal8Bit(saveTo) + (hardware ? "/hardware" : "/software");
            original.save(name + "-original.png");
            result.save(name + "-decoded.png");
        }
    }

    // Another resolution in the middle of the stream, as when the slave's display changes.
    D3D11_TEXTURE2D_DESC desc = {};
    capture.picture()->GetDesc(&desc);
    const QSize half = capture.screen().size() / 2;
    const bool resized = encoder.open(capture.device(), QSize(int(desc.Width), int(desc.Height)), half, capture.rotation(), hardware)
        && send(true) && send(false) && decoder.size() == encoder.size();
    failures += !resized;
    std::printf("%s  goes on at %dx%d\n", resized ? "ok  " : "FAIL", decoder.size().width(), decoder.size().height());
    return failures;
}

} // namespace

int main(int argc, char **argv)
{
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 8;
    const char *saveTo = argc > 2 ? argv[2] : nullptr; // a folder for pictures of the test window
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::atomic<bool> stop{ false };
    std::thread animation([&stop] { animate(stop); });
    int failures = check(true, seconds, saveTo);
    failures += check(false, seconds, saveTo);
    stop = true;
    animation.join();
    std::printf("%d failure(s)\n", failures);
    return failures;
}
