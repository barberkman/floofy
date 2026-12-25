#pragma once

#include "VideoConverter.h"

#include <mfidl.h>
#include <mftransform.h>

#include <QByteArray>
#include <QSize>

// Turns the H.264 of a VideoEncoder back into pictures, on the graphics card. The newest one is
// always in the same texture, which another device on that card can open too.
class VideoDecoder
{
public:
    VideoDecoder();
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder &) = delete;
    VideoDecoder &operator=(const VideoDecoder &) = delete;

    // adapter: the graphics card to decode on, the one that shows the picture.
    bool open(const LUID &adapter);
    bool isOpen() const { return m_decoder != nullptr; }

    // Decodes one frame. pictures: how many came out of it, normally one. False when the stream
    // cannot be decoded; go on with a key frame.
    bool decode(const QByteArray &data, int &pictures);

    ID3D11Device *device() const { return m_device.Get(); }
    // The newest picture, RGBA. Guarded by a keyed mutex, key 0; replaced when the size changes.
    ID3D11Texture2D *picture() const { return m_picture.Get(); }
    HANDLE sharedHandle() const { return m_shared; }
    QSize size() const { return m_size; }

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool chooseOutput();
    bool takeOutput(int &pictures, bool &more);

    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext> m_context;
    ComPtr<IMFDXGIDeviceManager> m_manager;
    ComPtr<IMFTransform> m_decoder;
    VideoConverter m_converter;
    ComPtr<ID3D11Texture2D> m_picture;
    HANDLE m_shared = nullptr;
    QSize m_size;
    qint64 m_time = 0;
};
