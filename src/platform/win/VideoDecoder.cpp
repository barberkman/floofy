#include "VideoDecoder.h"

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <wmcodecdsp.h>

using Microsoft::WRL::ComPtr;

namespace {
constexpr DWORD kPictureWaitMs = 100; // the window holds the picture only while it copies it
}

VideoDecoder::VideoDecoder()
{
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
}

VideoDecoder::~VideoDecoder()
{
    m_decoder.Reset();
    m_manager.Reset();
    MFShutdown();
}

bool VideoDecoder::open(const LUID &luid)
{
    m_decoder.Reset();
    m_picture.Reset();
    m_size = QSize();
    m_time = 0;

    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || FAILED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter))))
        return false;
    m_device = D3D::createDevice(adapter.Get());
    if (!m_device)
        return false;
    m_device->GetImmediateContext(m_context.ReleaseAndGetAddressOf());

    ComPtr<IMFTransform> decoder;
    ComPtr<IMFAttributes> attributes;
    UINT token = 0;
    if (FAILED(CoCreateInstance(CLSID_CMSH264DecoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&decoder)))
        || FAILED(decoder->GetAttributes(&attributes)))
        return false;
    attributes->SetUINT32(CODECAPI_AVLowLatencyMode, TRUE); // out with every picture at once
    if (FAILED(MFCreateDXGIDeviceManager(&token, m_manager.ReleaseAndGetAddressOf()))
        || FAILED(m_manager->ResetDevice(m_device.Get(), token))
        || FAILED(decoder->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(m_manager.Get()))))
        return false;

    ComPtr<IMFMediaType> input;
    MFCreateMediaType(&input);
    input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    if (FAILED(decoder->SetInputType(0, input.Get(), 0)))
        return false;
    m_decoder = decoder;
    if (!chooseOutput() || FAILED(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0))
        || FAILED(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0))) {
        m_decoder.Reset();
        return false;
    }
    return true;
}

// Called at first with the decoder's guess, then again once the stream has told the real size.
bool VideoDecoder::chooseOutput()
{
    ComPtr<IMFMediaType> type;
    for (DWORD i = 0; SUCCEEDED(m_decoder->GetOutputAvailableType(0, i, type.ReleaseAndGetAddressOf())); ++i) {
        GUID format = {};
        type->GetGUID(MF_MT_SUBTYPE, &format);
        if (format != MFVideoFormat_NV12)
            continue;
        m_size = QSize(); // the next picture makes its texture anew
        return SUCCEEDED(m_decoder->SetOutputType(0, type.Get(), 0));
    }
    return false;
}

bool VideoDecoder::decode(const QByteArray &data, int &pictures)
{
    pictures = 0;
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFSample> sample;
    BYTE *bytes = nullptr;
    if (!m_decoder || FAILED(MFCreateMemoryBuffer(DWORD(data.size()), &buffer)) || FAILED(buffer->Lock(&bytes, nullptr, nullptr)))
        return false;
    memcpy(bytes, data.constData(), size_t(data.size()));
    buffer->Unlock();
    buffer->SetCurrentLength(DWORD(data.size()));
    MFCreateSample(&sample);
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(m_time++); // only the order matters
    if (FAILED(m_decoder->ProcessInput(0, sample.Get(), 0)))
        return false;
    for (bool more = true; more;) {
        if (!takeOutput(pictures, more))
            return false;
    }
    return true;
}

bool VideoDecoder::takeOutput(int &pictures, bool &more)
{
    MFT_OUTPUT_DATA_BUFFER output = {}; // the decoder brings its own textures
    DWORD status = 0;
    const HRESULT result = m_decoder->ProcessOutput(0, 1, &output, &status);
    if (output.pEvents)
        output.pEvents->Release();
    ComPtr<IMFSample> sample;
    sample.Attach(output.pSample);
    more = result == S_OK;
    if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
        return true;
    if (result == MF_E_TRANSFORM_STREAM_CHANGE)
        return more = chooseOutput();
    if (FAILED(result) || !sample)
        return false;

    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFDXGIBuffer> surface;
    ComPtr<ID3D11Texture2D> decoded;
    UINT slice = 0;
    if (FAILED(sample->GetBufferByIndex(0, &buffer)) || FAILED(buffer.As(&surface))
        || FAILED(surface->GetResource(IID_PPV_ARGS(&decoded))) || FAILED(surface->GetSubresourceIndex(&slice)))
        return false;

    if (!m_size.isValid()) {
        // The picture itself is a part of the decoder's texture.
        ComPtr<IMFMediaType> type;
        MFVideoArea area = {};
        UINT32 width = 0;
        UINT32 height = 0;
        if (FAILED(m_decoder->GetOutputCurrentType(0, &type)))
            return false;
        if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8 *>(&area), sizeof(area), nullptr)))
            m_size = QSize(area.Area.cx, area.Area.cy);
        else if (SUCCEEDED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)))
            m_size = QSize(int(width), int(height));
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = UINT(m_size.width());
        desc.Height = UINT(m_size.height());
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // what Qt expects of a texture it is given
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        ComPtr<IDXGIResource> shared;
        if (!m_converter.open(m_device.Get(), m_size, m_size)
            || FAILED(m_device->CreateTexture2D(&desc, nullptr, m_picture.ReleaseAndGetAddressOf()))
            || FAILED(m_picture.As(&shared)) || FAILED(shared->GetSharedHandle(&m_shared))) {
            m_size = QSize();
            return false;
        }
    }

    ComPtr<IDXGIKeyedMutex> mutex;
    m_picture.As(&mutex);
    if (mutex->AcquireSync(0, kPictureWaitMs) != S_OK)
        return true; // skip this one rather than stall
    const bool converted = m_converter.convert(decoded.Get(), slice, m_picture.Get());
    m_context->Flush();
    mutex->ReleaseSync(0);
    pictures += converted;
    return converted;
}
