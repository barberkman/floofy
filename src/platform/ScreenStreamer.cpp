#include "ScreenStreamer.h"

#include "StreamerSupport.h" // this system's; the build knows its folder
#include "core/Clock.h"

#include <QBuffer>

using namespace floofy;

namespace {

constexpr int kIdleMs = 100;  // how long to wait for a change before looking for a stop
constexpr int kRetryMs = 250; // while the screen cannot be captured
constexpr int kPatience = 6;  // tries before that is reported: for a moment it is normal when displays change
// When motion stops, the last picture is encoded a few more times: that is what makes it sharp.
constexpr int kRepeats = 5;
constexpr int kRepeatMs = 30;
constexpr int kHardwareFailures = 3; // then the processor does it

CursorShape shapeOf(const ScreenCapture::Cursor &cursor)
{
    CursorShape shape;
    shape.visible = cursor.visible;
    shape.hotX = cursor.hotSpot.x();
    shape.hotY = cursor.hotSpot.y();
    if (!cursor.image.isNull()) {
        QBuffer buffer(&shape.png);
        buffer.open(QIODevice::WriteOnly);
        cursor.image.save(&buffer, "PNG");
    }
    return shape;
}

} // namespace

ScreenStreamer::~ScreenStreamer()
{
    stop();
}

void ScreenStreamer::start()
{
    stop();
    m_stop = false;
    m_requests = 0;
    m_keyFrame = false;
    m_thread = std::thread([this] { run(); });
}

void ScreenStreamer::stop()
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

void ScreenStreamer::request(bool keyFrame)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_requests;
        m_keyFrame = m_keyFrame || keyFrame;
    }
    m_wake.notify_one();
}

bool ScreenStreamer::waitForRequest()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    m_wake.wait(lock, [this] { return m_stop || m_requests > 0; });
    return !m_stop;
}

void ScreenStreamer::pause(int ms)
{
    std::unique_lock<std::mutex> lock(m_mutex);
    m_wake.wait_for(lock, std::chrono::milliseconds(ms), [this] { return m_stop; });
}

void ScreenStreamer::run()
{
    const StreamingThread thread;
    ScreenCapture capture;
    VideoEncoder encoder;
    int generation = 0; // of the capture that the encoder was opened for; 0: it must be opened
    int repeats = 0;
    int hardwareFailures = 0;
    int misses = 0; // tries in a row without a picture
    ScreenState reported;

    const auto report = [&](quint8 status) {
        const QRect screen = capture.screen();
        if (reported.status == status && QRect(reported.x, reported.y, reported.width, reported.height) == screen)
            return;
        reported = { status, screen.x(), screen.y(), screen.width(), screen.height() };
        emit stateChanged(reported);
    };

    while (waitForRequest()) {
        const ScreenCapture::Result result = capture.next(repeats > 0 ? kRepeatMs : kIdleMs);
        if (capture.takeCursorChange())
            emit cursorChanged(shapeOf(capture.cursor()));
        if (result != ScreenCapture::Result::Picture && result != ScreenCapture::Result::Unchanged) {
            if (result == ScreenCapture::Result::Protected)
                report(ScreenStatus::Protected);
            else if (++misses >= kPatience)
                report(result == ScreenCapture::Result::NoDisplay ? ScreenStatus::NoDisplay : ScreenStatus::Failed);
            pause(kRetryMs);
            continue;
        }
        misses = 0;
        if (!capture.picture())
            continue; // the display is just changing

        bool keyFrame = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            keyFrame = m_keyFrame;
        }
        const bool changed = result == ScreenCapture::Result::Picture;
        if (changed)
            repeats = kRepeats;
        else if (repeats > 0)
            --repeats;
        else if (!keyFrame && generation == capture.generation())
            continue;

        if (generation != capture.generation()) {
            if (!openEncoder(encoder, capture, hardwareFailures < kHardwareFailures)) {
                report(ScreenStatus::Failed);
                pause(kRetryMs);
                continue;
            }
            generation = capture.generation();
            keyFrame = true;
        }

        const quint64 started = nowUs();
        QList<VideoEncoder::Frame> frames;
        if (!encoder.encode(capture.picture(), keyFrame, frames)) {
            hardwareFailures += encoder.isHardware();
            generation = 0;
            pause(kIdleMs);
            continue;
        }
        report(ScreenStatus::Showing);
        {
            // An encoder may keep a frame back and hand out two later, so this can go below zero.
            std::lock_guard<std::mutex> lock(m_mutex);
            m_requests -= int(frames.size());
            if (keyFrame && !frames.isEmpty())
                m_keyFrame = false;
        }
        if (frames.isEmpty())
            repeats = qMax(repeats, 1);
        const quint32 age = changed ? pictureAgeUs(capture) : quint32(nowUs() - started);
        for (const VideoEncoder::Frame &encoded : std::as_const(frames))
            emit frame(VideoFrame{ encoded.key, age, encoded.data });
    }
}
