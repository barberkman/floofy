#include "VideoEncoder.h"

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <wrl/implements.h>

#include <chrono>
#include <condition_variable>
#include <mutex>

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT32 kFps = 60;
constexpr double kBitsPerPixel = 0.15; // of every frame; 33 Mbit/s at 2560x1440
constexpr QSize kLargest(4096, 2304);  // what H.264 allows at 60 fps in level 5.2
constexpr int kInputs = 4;
constexpr int kAnswerMs = 500; // a hardware encoder that takes longer than this has failed

void setCodec(ICodecAPI *codec, const GUID &property, UINT32 value)
{
    VARIANT v = {};
    v.vt = VT_UI4;
    v.ulVal = value;
    codec->SetValue(&property, &v);
}

void setCodecFlag(ICodecAPI *codec, const GUID &property, bool value)
{
    VARIANT v = {};
    v.vt = VT_BOOL;
    v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    codec->SetValue(&property, &v);
}

// Does the stream start with a sequence parameter set, before the picture itself?
bool hasHeader(const QByteArray &data)
{
    for (qsizetype at = data.indexOf(QByteArray("\0\0\1", 3)); at >= 0 && at + 3 < data.size();
         at = data.indexOf(QByteArray("\0\0\1", 3), at + 3)) {
        const int type = data[at + 3] & 0x1f;
        if (type == 7)
            return true;
        if (type == 1 || type == 5)
            return false;
    }
    return false;
}

} // namespace

// Counts the encoder's requests for input and its finished frames. Called on a thread of Media
// Foundation's.
class VideoEncoder::Events
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFAsyncCallback>
{
public:
    void start(IMFMediaEventGenerator *source)
    {
        m_source = source;
        m_source->BeginGetEvent(this, nullptr);
    }
    void stop()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_source.Reset();
    }

    bool waitForInput() { return wait(m_needInput); }
    bool waitForOutput() { return wait(m_haveOutput); }
    bool takeOutputNow()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_haveOutput > 0 && m_haveOutput-- > 0;
    }

    STDMETHODIMP GetParameters(DWORD *, DWORD *) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(IMFAsyncResult *result) override
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_source)
            return S_OK;
        ComPtr<IMFMediaEvent> event;
        MediaEventType type = MEUnknown;
        if (FAILED(m_source->EndGetEvent(result, &event)) || FAILED(event->GetType(&type)) || type == MEError)
            m_failed = true;
        m_needInput += type == METransformNeedInput;
        m_haveOutput += type == METransformHaveOutput;
        if (!m_failed)
            m_source->BeginGetEvent(this, nullptr);
        lock.unlock();
        m_wake.notify_one();
        return S_OK;
    }

private:
    bool wait(int &count)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_wake.wait_for(lock, std::chrono::milliseconds(kAnswerMs), [&] { return m_failed || count > 0; });
        if (m_failed || count == 0)
            return false;
        --count;
        return true;
    }

    std::mutex m_mutex;
    std::condition_variable m_wake;
    ComPtr<IMFMediaEventGenerator> m_source;
    int m_needInput = 0;
    int m_haveOutput = 0;
    bool m_failed = false;
};

VideoEncoder::VideoEncoder()
{
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
}

VideoEncoder::~VideoEncoder()
{
    close();
    MFShutdown();
}

bool VideoEncoder::open(ID3D11Device *device, const QSize &picture, const QSize &screen, int rotation, bool allowHardware)
{
    close();
    m_device = device;
    m_device->GetImmediateContext(m_context.ReleaseAndGetAddressOf());
    m_size = screen.width() > kLargest.width() || screen.height() > kLargest.height()
        ? screen.scaled(kLargest, Qt::KeepAspectRatio) : screen;
    m_size = QSize(m_size.width() & ~1, m_size.height() & ~1); // NV12 has one colour for 2x2 pixels
    if (!m_converter.open(device, picture, m_size, rotation))
        return false;
    if ((allowHardware && openHardware()) || openSoftware())
        return true;
    close();
    return false;
}

void VideoEncoder::close()
{
    if (m_listener)
        m_listener->stop();
    if (m_encoder && m_events) {
        ComPtr<IMFShutdown> shutdown;
        if (SUCCEEDED(m_encoder.As(&shutdown)))
            shutdown->Shutdown();
    }
    m_listener.Reset();
    m_events.Reset();
    m_codec.Reset();
    m_encoder.Reset();
    m_manager.Reset();
    m_staging.Reset();
    m_inputs.clear();
    m_header.clear();
    m_nextInput = 0;
    m_time = 0;
}

bool VideoEncoder::openHardware()
{
    // Only an encoder on the same graphics card can read the pictures without a detour.
    const LUID adapter = D3D::adapterOf(m_device.Get());
    ComPtr<IMFAttributes> where;
    MFCreateAttributes(&where, 1);
    where->SetBlob(MFT_ENUM_ADAPTER_LUID, reinterpret_cast<const UINT8 *>(&adapter), sizeof(adapter));
    const MFT_REGISTER_TYPE_INFO input = { MFMediaType_Video, MFVideoFormat_NV12 };
    const MFT_REGISTER_TYPE_INFO output = { MFMediaType_Video, MFVideoFormat_H264 };
    IMFActivate **found = nullptr;
    UINT32 count = 0;
    MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &input, &output, where.Get(),
             &found, &count);
    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<IMFAttributes> attributes;
        UINT token = 0;
        if (!m_encoder && SUCCEEDED(found[i]->ActivateObject(IID_PPV_ARGS(m_encoder.ReleaseAndGetAddressOf())))
            && SUCCEEDED(m_encoder->GetAttributes(&attributes))) {
            attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
            if (FAILED(MFCreateDXGIDeviceManager(&token, m_manager.ReleaseAndGetAddressOf()))
                || FAILED(m_manager->ResetDevice(m_device.Get(), token))
                || FAILED(m_encoder->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(m_manager.Get())))
                || FAILED(m_encoder.As(&m_events)) || !configure()) {
                m_events.Reset();
                m_encoder.Reset();
            }
        }
        found[i]->Release();
    }
    CoTaskMemFree(found);
    if (!m_encoder)
        return false;

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = UINT(m_size.width());
    desc.Height = UINT(m_size.height());
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_NV12;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_VIDEO_ENCODER;
    for (int i = 0; i < kInputs; ++i) {
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(m_device->CreateTexture2D(&desc, nullptr, &texture)))
            return false;
        m_inputs.push_back(texture);
    }
    m_listener = Microsoft::WRL::Make<Events>();
    m_listener->start(m_events.Get());
    return SUCCEEDED(m_encoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0))
        && SUCCEEDED(m_encoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

bool VideoEncoder::openSoftware()
{
    if (m_listener)
        m_listener->stop();
    m_listener.Reset();
    m_events.Reset();
    m_encoder.Reset();
    m_inputs.clear();
    if (FAILED(CoCreateInstance(CLSID_CMSH264EncoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_encoder))) || !configure())
        return false;

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = UINT(m_size.width());
    desc.Height = UINT(m_size.height());
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_NV12;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(m_device->CreateTexture2D(&desc, nullptr, &texture)))
        return false;
    m_inputs.push_back(texture);
    desc.BindFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return SUCCEEDED(m_device->CreateTexture2D(&desc, nullptr, &m_staging))
        && SUCCEEDED(m_encoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0))
        && SUCCEEDED(m_encoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

// The same settings for every encoder. The output comes first: the input types follow from it.
bool VideoEncoder::configure()
{
    const auto bitRate = UINT32(double(m_size.width()) * m_size.height() * kFps * kBitsPerPixel);
    if (FAILED(m_encoder.As(&m_codec)))
        return false;
    setCodec(m_codec.Get(), CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
    setCodec(m_codec.Get(), CODECAPI_AVEncCommonMeanBitRate, bitRate);
    setCodecFlag(m_codec.Get(), CODECAPI_AVLowLatencyMode, true);
    setCodec(m_codec.Get(), CODECAPI_AVEncMPVDefaultBPictureCount, 0); // they need pictures from the future
    setCodec(m_codec.Get(), CODECAPI_AVEncMPVGOPSize, 0x7fffffff);     // key frames only when asked for

    ComPtr<IMFMediaType> output;
    MFCreateMediaType(&output);
    output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    output->SetUINT32(MF_MT_AVG_BITRATE, bitRate);
    output->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    output->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    ComPtr<IMFMediaType> input;
    MFCreateMediaType(&input);
    input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    for (IMFMediaType *type : { output.Get(), input.Get() }) {
        MFSetAttributeSize(type, MF_MT_FRAME_SIZE, UINT32(m_size.width()), UINT32(m_size.height()));
        MFSetAttributeRatio(type, MF_MT_FRAME_RATE, kFps, 1);
        MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    }
    return SUCCEEDED(m_encoder->SetOutputType(0, output.Get(), 0)) && SUCCEEDED(m_encoder->SetInputType(0, input.Get(), 0));
}

VideoEncoder::ComPtr<IMFSample> VideoEncoder::makeInput(ID3D11Texture2D *picture)
{
    ID3D11Texture2D *texture = m_inputs[m_nextInput].Get();
    m_nextInput = (m_nextInput + 1) % m_inputs.size();
    if (!m_converter.convert(picture, 0, texture))
        return nullptr;

    ComPtr<IMFMediaBuffer> buffer;
    if (m_events) {
        if (FAILED(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), texture, 0, FALSE, &buffer)))
            return nullptr;
        DWORD length = 0;
        ComPtr<IMF2DBuffer> planes;
        if (SUCCEEDED(buffer.As(&planes)) && SUCCEEDED(planes->GetContiguousLength(&length)))
            buffer->SetCurrentLength(length);
    } else {
        // The processor's encoder wants the picture in memory, line after line.
        const int width = m_size.width();
        const int height = m_size.height();
        const DWORD length = DWORD(width * height * 3 / 2);
        BYTE *to = nullptr;
        D3D11_MAPPED_SUBRESOURCE from = {};
        m_context->CopyResource(m_staging.Get(), texture);
        if (FAILED(MFCreateMemoryBuffer(length, &buffer)) || FAILED(buffer->Lock(&to, nullptr, nullptr)))
            return nullptr;
        const bool mapped = SUCCEEDED(m_context->Map(m_staging.Get(), 0, D3D11_MAP_READ, 0, &from));
        if (mapped) {
            for (int y = 0; y < height * 3 / 2; ++y) // brightness, then half as many lines of colour
                memcpy(to + size_t(y) * width, static_cast<const BYTE *>(from.pData) + size_t(y) * from.RowPitch, size_t(width));
            m_context->Unmap(m_staging.Get(), 0);
        }
        buffer->Unlock();
        buffer->SetCurrentLength(length);
        if (!mapped)
            return nullptr;
    }

    ComPtr<IMFSample> sample;
    MFCreateSample(&sample);
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(m_time);
    sample->SetSampleDuration(10'000'000 / kFps);
    m_time += 10'000'000 / kFps;
    return sample;
}

bool VideoEncoder::encode(ID3D11Texture2D *picture, bool keyFrame, QList<Frame> &frames)
{
    const ComPtr<IMFSample> input = makeInput(picture);
    if (!input)
        return false;
    if (keyFrame)
        setCodec(m_codec.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);

    bool more = true;
    if (!m_events) {
        if (FAILED(m_encoder->ProcessInput(0, input.Get(), 0)))
            return false;
        while (more) {
            if (!takeOutput(frames, more))
                return false;
        }
        return true;
    }
    if (!m_listener->waitForInput() || FAILED(m_encoder->ProcessInput(0, input.Get(), 0)) || !m_listener->waitForOutput())
        return false;
    do {
        if (!takeOutput(frames, more))
            return false;
    } while (m_listener->takeOutputNow());
    return true;
}

// Fetches one encoded frame. more: there was one, and another may follow.
bool VideoEncoder::takeOutput(QList<Frame> &frames, bool &more)
{
    MFT_OUTPUT_STREAM_INFO info = {};
    m_encoder->GetOutputStreamInfo(0, &info);
    MFT_OUTPUT_DATA_BUFFER output = {};
    ComPtr<IMFSample> own;
    if (!(info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
        ComPtr<IMFMediaBuffer> buffer;
        MFCreateMemoryBuffer(qMax<DWORD>(info.cbSize, 1), &buffer);
        MFCreateSample(&own);
        own->AddBuffer(buffer.Get());
        output.pSample = own.Get();
    }
    DWORD status = 0;
    const HRESULT result = m_encoder->ProcessOutput(0, 1, &output, &status);
    if (output.pEvents)
        output.pEvents->Release();
    more = result == S_OK;
    if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
        return true;
    if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
        ComPtr<IMFMediaType> type;
        more = SUCCEEDED(m_encoder->GetOutputAvailableType(0, 0, &type)) && SUCCEEDED(m_encoder->SetOutputType(0, type.Get(), 0));
        return more;
    }
    if (FAILED(result))
        return false;
    ComPtr<IMFSample> sample = own;
    if (!own)
        sample.Attach(output.pSample);

    Frame frame;
    UINT32 clean = 0;
    frame.key = SUCCEEDED(sample->GetUINT32(MFSampleExtension_CleanPoint, &clean)) && clean;
    ComPtr<IMFMediaBuffer> buffer;
    BYTE *bytes = nullptr;
    DWORD length = 0;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&bytes, nullptr, &length)))
        return false;
    frame.data = QByteArray(reinterpret_cast<const char *>(bytes), length);
    buffer->Unlock();

    if (frame.key && !hasHeader(frame.data)) {
        if (m_header.isEmpty()) {
            ComPtr<IMFMediaType> type;
            UINT32 size = 0;
            if (SUCCEEDED(m_encoder->GetOutputCurrentType(0, &type)) && SUCCEEDED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size))) {
                m_header.resize(size);
                type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, reinterpret_cast<UINT8 *>(m_header.data()), size, nullptr);
            }
        }
        frame.data.prepend(m_header);
    }
    frames.append(frame);
    return true;
}
