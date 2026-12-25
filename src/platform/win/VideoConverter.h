#pragma once

#include <d3d11_4.h>
#include <wrl/client.h>

#include <QSize>

// Converts pictures between the screen's format (BGRA) and the video codec's (NV12) on the GPU,
// scaling and turning them on the way.
class VideoConverter
{
public:
    // rotation: clockwise quarter turns to apply.
    bool open(ID3D11Device *device, const QSize &from, const QSize &to, int rotation = 0);
    // Reads the given slice of `from` and writes `to`, both on the device from open().
    bool convert(ID3D11Texture2D *from, UINT slice, ID3D11Texture2D *to);

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    ComPtr<ID3D11VideoDevice> m_device;
    ComPtr<ID3D11VideoContext1> m_context;
    ComPtr<ID3D11VideoProcessorEnumerator> m_enumerator;
    ComPtr<ID3D11VideoProcessor> m_processor;
    QSize m_from;
};

namespace D3D {

// A device for the given adapter that video encoders and decoders can share between threads.
Microsoft::WRL::ComPtr<ID3D11Device> createDevice(IDXGIAdapter *adapter);
LUID adapterOf(ID3D11Device *device);

} // namespace D3D
