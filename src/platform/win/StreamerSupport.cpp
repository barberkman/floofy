#include "StreamerSupport.h"

#include <algorithm>

StreamingThread::StreamingThread()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    // Someone is looking, so the display must not go to sleep.
    SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
}

StreamingThread::~StreamingThread()
{
    SetThreadExecutionState(ES_CONTINUOUS);
    CoUninitialize();
}

bool openEncoder(VideoEncoder &encoder, const ScreenCapture &capture, bool allowHardware)
{
    D3D11_TEXTURE2D_DESC desc = {};
    capture.picture()->GetDesc(&desc);
    return encoder.open(capture.device(), QSize(int(desc.Width), int(desc.Height)), capture.screen().size(),
                        capture.rotation(), allowHardware);
}

quint32 pictureAgeUs(const ScreenCapture &capture)
{
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    const qint64 age = (now.QuadPart - qint64(capture.presentedAt())) * 1000000 / frequency.QuadPart;
    return quint32(std::clamp<qint64>(age, 0, 10 * 1000 * 1000));
}
