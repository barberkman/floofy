#pragma once

#include "CfPtr.h"

#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <QByteArray>
#include <QList>
#include <QSize>

// Turns pictures of the screen into H.264 with as little delay as possible: with the Mac's video
// hardware where it can, otherwise on the processor.
class VideoEncoder
{
public:
    struct Frame
    {
        QByteArray data; // Annex B; a key frame starts with the parameter sets
        bool key = false;
    };

    VideoEncoder() = default;
    ~VideoEncoder() { close(); }
    VideoEncoder(const VideoEncoder &) = delete;
    VideoEncoder &operator=(const VideoEncoder &) = delete;

    // The size of the video for a screen of that size: the same, or smaller when H.264 cannot.
    static QSize sizeFor(const QSize &screen);

    // size: of the pictures given to encode(), from sizeFor().
    bool open(const QSize &size, bool allowHardware = true);
    void close();
    bool isOpen() const { return bool(m_session); }
    bool isHardware() const { return m_hardware; }
    QSize size() const { return m_size; }

    // Encodes one picture and returns what is ready, which normally is just that one. False when
    // the encoder has failed and must be opened again.
    bool encode(CVPixelBufferRef picture, bool keyFrame, QList<Frame> &frames);

private:
    static void onFrame(void *self, void *, OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sample);

    CfPtr<VTCompressionSessionRef> m_session;
    QSize m_size;
    bool m_hardware = false;
    int64_t m_time = 0;
    QList<Frame> m_frames; // of the picture being encoded
    bool m_failed = false;
};
