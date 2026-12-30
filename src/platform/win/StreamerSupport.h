#pragma once

#include "ScreenCapture.h"
#include "VideoEncoder.h"

// What ScreenStreamer needs to know about Windows.

// Exists while the calling thread captures and encodes.
class StreamingThread
{
public:
    StreamingThread();
    ~StreamingThread();
    StreamingThread(const StreamingThread &) = delete;
    StreamingThread &operator=(const StreamingThread &) = delete;
};

// For the pictures the capture has now.
bool openEncoder(VideoEncoder &encoder, const ScreenCapture &capture, bool allowHardware);
// Since the screen showed the capture's picture.
quint32 pictureAgeUs(const ScreenCapture &capture);
