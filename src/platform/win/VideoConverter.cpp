#include "VideoConverter.h"

#include <iterator>

using Microsoft::WRL::ComPtr;

bool VideoConverter::open(ID3D11Device *device, const QSize &from, const QSize &to, int rotation)
{
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(m_device.ReleaseAndGetAddressOf())))
        || FAILED(context.As(&m_context)))
        return false;

    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc = {};
    desc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    desc.InputFrameRate = desc.OutputFrameRate = { 60, 1 };
    desc.InputWidth = UINT(from.width());
    desc.InputHeight = UINT(from.height());
    desc.OutputWidth = UINT(to.width());
    desc.OutputHeight = UINT(to.height());
    desc.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
    if (FAILED(m_device->CreateVideoProcessorEnumerator(&desc, m_enumerator.ReleaseAndGetAddressOf()))
        || FAILED(m_device->CreateVideoProcessor(m_enumerator.Get(), 0, m_processor.ReleaseAndGetAddressOf())))
        return false;

    m_from = from;
    // The screen is full-range RGB; the video is BT.709 with the usual limited range.
    m_context->VideoProcessorSetStreamAutoProcessingMode(m_processor.Get(), 0, FALSE);
    m_context->VideoProcessorSetStreamRotation(m_processor.Get(), 0, rotation != 0, D3D11_VIDEO_PROCESSOR_ROTATION(rotation));
    return true;
}

bool VideoConverter::convert(ID3D11Texture2D *from, UINT slice, ID3D11Texture2D *to)
{
    const auto colorSpace = [](ID3D11Texture2D *texture) {
        D3D11_TEXTURE2D_DESC desc = {};
        texture->GetDesc(&desc);
        return desc.Format == DXGI_FORMAT_NV12 ? DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709
                                               : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    };
    m_context->VideoProcessorSetStreamColorSpace1(m_processor.Get(), 0, colorSpace(from));
    m_context->VideoProcessorSetOutputColorSpace1(m_processor.Get(), colorSpace(to));
    // A decoder's textures are padded to whole blocks; only the picture itself counts.
    const RECT source = { 0, 0, m_from.width(), m_from.height() };
    m_context->VideoProcessorSetStreamSourceRect(m_processor.Get(), 0, TRUE, &source);

    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inputDesc = {};
    inputDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    inputDesc.Texture2D.ArraySlice = slice;
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outputDesc = {};
    outputDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11VideoProcessorInputView> input;
    ComPtr<ID3D11VideoProcessorOutputView> output;
    if (FAILED(m_device->CreateVideoProcessorInputView(from, m_enumerator.Get(), &inputDesc, &input))
        || FAILED(m_device->CreateVideoProcessorOutputView(to, m_enumerator.Get(), &outputDesc, &output)))
        return false;
    D3D11_VIDEO_PROCESSOR_STREAM stream = {};
    stream.Enable = TRUE;
    stream.pInputSurface = input.Get();
    return SUCCEEDED(m_context->VideoProcessorBlt(m_processor.Get(), output.Get(), 0, 1, &stream));
}

ComPtr<ID3D11Device> D3D::createDevice(IDXGIAdapter *adapter)
{
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    ComPtr<ID3D11Device> device;
    if (FAILED(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels,
                                 UINT(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, nullptr)))
        return nullptr;
    // Media Foundation uses the device from threads of its own.
    ComPtr<ID3D11Multithread> threads;
    if (SUCCEEDED(device.As(&threads)))
        threads->SetMultithreadProtected(TRUE);
    return device;
}

LUID D3D::adapterOf(ID3D11Device *device)
{
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc = {};
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)))
        adapter->GetDesc(&desc);
    return desc.AdapterLuid;
}
