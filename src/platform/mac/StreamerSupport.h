#pragma once

#include "ScreenCapture.h"
#include "VideoEncoder.h"

#include <IOKit/pwr_mgt/IOPMLib.h>

// What ScreenStreamer needs to know about macOS.

// Exists while the calling thread captures and encodes.
class StreamingThread
{
public:
    StreamingThread();
    ~StreamingThread();
    StreamingThread(const StreamingThread &) = delete;
    StreamingThread &operator=(const StreamingThread &) = delete;

private:
    IOPMAssertionID m_awake = kIOPMNullAssertionID;
};

// For the pictures the capture has now.
bool openEncoder(VideoEncoder &encoder, const ScreenCapture &capture, bool allowHardware);
// Since the screen showed the capture's picture.
quint32 pictureAgeUs(const ScreenCapture &capture);
