#include "VideoEncoder.h"

#include "core/AnnexB.h"

#import <Foundation/Foundation.h>

using namespace floofy;

namespace {

// As on Windows, see win/VideoEncoder.cpp.
constexpr int kFps = 60;
constexpr double kBitsPerPixel = 0.15; // of every frame; 33 Mbit/s at 2560x1440
constexpr QSize kLargest(4096, 2304);  // what H.264 allows at 60 fps in level 5.2

} // namespace

QSize VideoEncoder::sizeFor(const QSize &screen)
{
    const QSize size = screen.width() > kLargest.width() || screen.height() > kLargest.height()
        ? screen.scaled(kLargest, Qt::KeepAspectRatio) : screen;
    return QSize(size.width() & ~1, size.height() & ~1); // there is one colour for 2x2 pixels
}

bool VideoEncoder::open(const QSize &size, bool allowHardware)
{
    close();
    // There also is a mode for low latency, but it drops every picture of the largest size, and this is
    // as fast: encode() waits for each picture.
    NSDictionary *encoder = @{ (__bridge NSString *) kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder: @(allowHardware) };
    if (VTCompressionSessionCreate(nullptr, size.width(), size.height(), kCMVideoCodecType_H264, (__bridge CFDictionaryRef) encoder,
                                   nullptr, nullptr, onFrame, this, m_session.out()) != noErr)
        return false;
    const auto bitRate = int(double(size.width()) * size.height() * kFps * kBitsPerPixel);
    NSDictionary *settings = @{
        (__bridge NSString *) kVTCompressionPropertyKey_RealTime: @YES,
        (__bridge NSString *) kVTCompressionPropertyKey_AllowFrameReordering: @NO, // it needs pictures from the future
        (__bridge NSString *) kVTCompressionPropertyKey_ProfileLevel: (__bridge NSString *) kVTProfileLevel_H264_High_AutoLevel,
        (__bridge NSString *) kVTCompressionPropertyKey_AverageBitRate: @(bitRate),
        (__bridge NSString *) kVTCompressionPropertyKey_ExpectedFrameRate: @(kFps),
        (__bridge NSString *) kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality: @YES,
        (__bridge NSString *) kVTCompressionPropertyKey_MaxKeyFrameInterval: @(INT_MAX), // only when asked for
        (__bridge NSString *) kVTCompressionPropertyKey_ColorPrimaries: (__bridge NSString *) kCMFormatDescriptionColorPrimaries_ITU_R_709_2,
        (__bridge NSString *) kVTCompressionPropertyKey_TransferFunction: (__bridge NSString *) kCMFormatDescriptionTransferFunction_ITU_R_709_2,
        (__bridge NSString *) kVTCompressionPropertyKey_YCbCrMatrix: (__bridge NSString *) kCMFormatDescriptionYCbCrMatrix_ITU_R_709_2,
    };
    // One by one, as an encoder need not know all of them.
    [settings enumerateKeysAndObjectsUsingBlock:^(NSString *key, id value, BOOL *) {
        VTSessionSetProperty(m_session.get(), (__bridge CFStringRef) key, (__bridge CFTypeRef) value);
    }];
    if (VTCompressionSessionPrepareToEncodeFrames(m_session.get()) != noErr) {
        close();
        return false;
    }
    CfPtr<CFBooleanRef> hardware;
    VTSessionCopyProperty(m_session.get(), kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder, nullptr, hardware.out());
    m_hardware = hardware && CFBooleanGetValue(hardware.get());
    m_size = size;
    return true;
}

void VideoEncoder::close()
{
    if (m_session)
        VTCompressionSessionInvalidate(m_session.get());
    m_session.reset();
    m_hardware = false;
    m_time = 0;
}

bool VideoEncoder::encode(CVPixelBufferRef picture, bool keyFrame, QList<Frame> &frames)
{
    if (!m_session)
        return false;
    m_frames.clear();
    m_failed = false;
    NSDictionary *options = keyFrame ? @{ (__bridge NSString *) kVTEncodeFrameOptionKey_ForceKeyFrame: @YES } : nil;
    // Only the order of the times matters, but the rate control takes them for real.
    const CMTime time = CMTimeMake(m_time++, kFps);
    if (VTCompressionSessionEncodeFrame(m_session.get(), picture, time, kCMTimeInvalid, (__bridge CFDictionaryRef) options, nullptr, nullptr) != noErr
        || VTCompressionSessionCompleteFrames(m_session.get(), kCMTimeInvalid) != noErr || m_failed)
        return false;
    frames += m_frames;
    return true;
}

// Called on a thread of VideoToolbox's, while encode() waits for it.
void VideoEncoder::onFrame(void *context, void *, OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sample)
{
    auto *self = static_cast<VideoEncoder *>(context);
    if (status != noErr) {
        self->m_failed = true;
        return;
    }
    if (!sample || (flags & kVTEncodeInfo_FrameDropped))
        return;

    Frame frame;
    const CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    frame.key = !attachments || CFArrayGetCount(attachments) == 0
        || !CFDictionaryContainsKey(CFDictionaryRef(CFArrayGetValueAtIndex(attachments, 0)), kCMSampleAttachmentKey_NotSync);
    const CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
    int lengthSize = 4;
    size_t sets = 0;
    CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, 0, nullptr, nullptr, &sets, &lengthSize);
    for (size_t i = 0; frame.key && i < sets; ++i) {
        const uint8_t *set = nullptr;
        size_t size = 0;
        if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, i, &set, &size, nullptr, nullptr) != noErr)
            continue;
        const QByteArrayView unit(set, qsizetype(size));
        // The hardware does not say that there is nothing to wait for.
        if (unitType(unit) == NalType::SequenceParameters)
            appendWithStartCode(frame.data, withoutReordering(unit));
        else
            appendWithStartCode(frame.data, unit);
    }

    const CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
    QByteArray units(qsizetype(block ? CMBlockBufferGetDataLength(block) : 0), Qt::Uninitialized);
    std::optional<QByteArray> stream;
    if (block && CMBlockBufferCopyDataBytes(block, 0, size_t(units.size()), units.data()) == noErr)
        stream = toStream(units, lengthSize);
    if (!stream) {
        self->m_failed = true;
        return;
    }
    frame.data += *stream;
    self->m_frames.append(frame);
}
