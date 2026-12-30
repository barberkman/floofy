#pragma once

#include "CfPtr.h"

#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <QByteArray>

// Turns the H.264 of a VideoEncoder back into pictures, on the graphics card.
class VideoDecoder
{
public:
    ~VideoDecoder() { close(); }

    // Decodes one frame of the stream. pictures: how many came out of it, normally one. False when the
    // stream cannot be decoded; go on with a key frame.
    bool decode(const QByteArray &data, int &pictures);
    void close();

    // The newest picture, BGRA. It is not written to any more, so it can be kept.
    const CfPtr<CVPixelBufferRef> &picture() const { return m_picture; }

private:
    bool open(const QByteArray &sequence, const QByteArray &parameters);
    static void onPicture(void *self, void *, OSStatus status, VTDecodeInfoFlags, CVImageBufferRef picture, CMTime, CMTime);

    CfPtr<CMVideoFormatDescriptionRef> m_format;
    CfPtr<VTDecompressionSessionRef> m_session;
    QByteArray m_sequence, m_parameters; // what the session was made for
    CfPtr<CVPixelBufferRef> m_picture;
    // Of the frame being decoded.
    int m_pictures = 0;
    bool m_failed = false;
};
