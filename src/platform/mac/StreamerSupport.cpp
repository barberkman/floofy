#include "StreamerSupport.h"

#include <mach/mach_time.h>
#include <pthread.h>

#include <algorithm>

StreamingThread::StreamingThread()
{
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    // Someone is looking, so the display must not go to sleep. If it is, it has to wake up.
    IOPMAssertionID activity = kIOPMNullAssertionID;
    IOPMAssertionDeclareUserActivity(CFSTR("Floofy shows this screen"), kIOPMUserActiveLocal, &activity);
    IOPMAssertionCreateWithName(kIOPMAssertPreventUserIdleDisplaySleep, kIOPMAssertionLevelOn, CFSTR("Floofy shows this screen"), &m_awake);
}

StreamingThread::~StreamingThread()
{
    if (m_awake != kIOPMNullAssertionID)
        IOPMAssertionRelease(m_awake);
}

bool openEncoder(VideoEncoder &encoder, const ScreenCapture &capture, bool allowHardware)
{
    const CVPixelBufferRef picture = capture.picture();
    return encoder.open(QSize(int(CVPixelBufferGetWidth(picture)), int(CVPixelBufferGetHeight(picture))), allowHardware);
}

quint32 pictureAgeUs(const ScreenCapture &capture)
{
    static const mach_timebase_info_data_t base = [] {
        mach_timebase_info_data_t info;
        mach_timebase_info(&info);
        return info;
    }();
    const qint64 ticks = qint64(mach_absolute_time() - capture.presentedAt());
    return quint32(std::clamp<qint64>(ticks * base.numer / base.denom / 1000, 0, 10 * 1000 * 1000));
}
