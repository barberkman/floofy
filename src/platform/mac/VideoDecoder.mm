#include "VideoDecoder.h"

#include "core/AnnexB.h"

#import <Foundation/Foundation.h>

using namespace floofy;

namespace {

// The description of the stream that Apple makes of its parameter sets, with the colours that Floofy
// always uses. Not every encoder on Windows writes them into the stream.
CfPtr<CMVideoFormatDescriptionRef> describe(const QByteArray &sequence, const QByteArray &parameters)
{
    const uint8_t *sets[] = { reinterpret_cast<const uint8_t *>(sequence.constData()), reinterpret_cast<const uint8_t *>(parameters.constData()) };
    const size_t sizes[] = { size_t(sequence.size()), size_t(parameters.size()) };
    CfPtr<CMFormatDescriptionRef> plain;
    if (CMVideoFormatDescriptionCreateFromH264ParameterSets(nullptr, 2, sets, sizes, 4, plain.out()) != noErr)
        return {};
    NSMutableDictionary *extensions = [(__bridge NSDictionary *) CMFormatDescriptionGetExtensions(plain.get()) mutableCopy];
    extensions[(__bridge NSString *) kCMFormatDescriptionExtension_ColorPrimaries] = (__bridge NSString *) kCMFormatDescriptionColorPrimaries_ITU_R_709_2;
    extensions[(__bridge NSString *) kCMFormatDescriptionExtension_TransferFunction] = (__bridge NSString *) kCMFormatDescriptionTransferFunction_ITU_R_709_2;
    extensions[(__bridge NSString *) kCMFormatDescriptionExtension_YCbCrMatrix] = (__bridge NSString *) kCMFormatDescriptionYCbCrMatrix_ITU_R_709_2;
    extensions[(__bridge NSString *) kCMFormatDescriptionExtension_FullRangeVideo] = @NO;
    const CMVideoDimensions size = CMVideoFormatDescriptionGetDimensions(plain.get());
    CfPtr<CMVideoFormatDescriptionRef> format;
    if (CMVideoFormatDescriptionCreate(nullptr, kCMVideoCodecType_H264, size.width, size.height, (__bridge CFDictionaryRef) extensions, format.out()) != noErr)
        return {};
    return format;
}

} // namespace

bool VideoDecoder::open(const QByteArray &sequence, const QByteArray &parameters)
{
    close();
    m_format = describe(sequence, parameters);
    if (!m_format)
        return false;
    NSDictionary *pictures = @{
        (__bridge NSString *) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA), // what Qt takes
        (__bridge NSString *) kCVPixelBufferMetalCompatibilityKey: @YES,
    };
    const VTDecompressionOutputCallbackRecord callback = { onPicture, this };
    if (VTDecompressionSessionCreate(nullptr, m_format.get(), nullptr, (__bridge CFDictionaryRef) pictures, &callback, m_session.out()) != noErr)
        return false;
    VTSessionSetProperty(m_session.get(), kVTDecompressionPropertyKey_RealTime, kCFBooleanTrue);
    m_sequence = sequence;
    m_parameters = parameters;
    return true;
}

void VideoDecoder::close()
{
    if (m_session)
        VTDecompressionSessionInvalidate(m_session.get());
    m_session.reset();
    m_format.reset();
    m_sequence.clear();
    m_parameters.clear();
}

bool VideoDecoder::decode(const QByteArray &data, int &pictures)
{
    pictures = 0;
    QByteArray sequence, parameters, frame;
    frame.reserve(data.size() + 16);
    for (const QByteArrayView unit : splitUnits(data)) {
        switch (unitType(unit)) {
        case NalType::SequenceParameters: sequence = unit.toByteArray(); break;
        case NalType::PictureParameters: parameters = unit.toByteArray(); break;
        default: appendWithLength(frame, unit);
        }
    }
    // The size of the pictures may change with every key frame.
    if (!sequence.isEmpty() && !parameters.isEmpty() && (sequence != m_sequence || parameters != m_parameters)
        && !open(sequence, parameters))
        return false;
    if (!m_session)
        return false;
    if (frame.isEmpty())
        return true;

    CfPtr<CMBlockBufferRef> block;
    CfPtr<CMSampleBufferRef> sample;
    const size_t size = size_t(frame.size());
    // The session is done with the memory when it returns.
    if (CMBlockBufferCreateWithMemoryBlock(nullptr, frame.data(), size, kCFAllocatorNull, nullptr, 0, size, 0, block.out()) != noErr
        || CMSampleBufferCreateReady(nullptr, block.get(), m_format.get(), 1, 0, nullptr, 1, &size, sample.out()) != noErr)
        return false;
    m_pictures = 0;
    m_failed = false;
    const OSStatus status = VTDecompressionSessionDecodeFrame(m_session.get(), sample.get(), 0, nullptr, nullptr);
    pictures = m_pictures;
    return status == noErr && !m_failed;
}

// Called from within VTDecompressionSessionDecodeFrame(), as it was not told to do it later.
void VideoDecoder::onPicture(void *context, void *, OSStatus status, VTDecodeInfoFlags, CVImageBufferRef picture, CMTime, CMTime)
{
    auto *self = static_cast<VideoDecoder *>(context);
    if (status != noErr || !picture) {
        self->m_failed = true;
        return;
    }
    self->m_picture = CfPtr<CVPixelBufferRef>::shared(picture);
    ++self->m_pictures;
}
