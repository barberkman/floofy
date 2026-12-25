#pragma once

#include "VideoConverter.h"

#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>

#include <QByteArray>
#include <QList>
#include <QSize>

#include <vector>

// Turns pictures of the screen into H.264 with as little delay as possible: on the graphics card
// where it can, otherwise with Windows' own encoder on the processor.
class VideoEncoder
{
public:
    struct Frame
    {
        QByteArray data; // Annex B; a key frame starts with the parameter sets
        bool key = false;
    };

    VideoEncoder();
    ~VideoEncoder();
    VideoEncoder(const VideoEncoder &) = delete;
    VideoEncoder &operator=(const VideoEncoder &) = delete;

    // picture: the size of the textures given to encode(); rotation as in VideoConverter. screen:
    // the picture's size once turned. The video has that size, or smaller when H.264 cannot.
    bool open(ID3D11Device *device, const QSize &picture, const QSize &screen, int rotation, bool allowHardware = true);
    void close();
    bool isOpen() const { return m_encoder != nullptr; }
    bool isHardware() const { return m_events != nullptr; }
    QSize size() const { return m_size; }

    // Encodes one picture and returns what is ready, which normally is just that one. False when
    // the encoder has failed and must be opened again.
    bool encode(ID3D11Texture2D *picture, bool keyFrame, QList<Frame> &frames);

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    class Events;

    bool openHardware();
    bool openSoftware();
    bool configure();
    ComPtr<IMFSample> makeInput(ID3D11Texture2D *picture);
    bool takeOutput(QList<Frame> &frames, bool &more);

    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext> m_context;
    VideoConverter m_converter;
    std::vector<ComPtr<ID3D11Texture2D>> m_inputs; // NV12, used in turn: the encoder may still read the last one
    size_t m_nextInput = 0;
    ComPtr<ID3D11Texture2D> m_staging; // software only

    ComPtr<IMFDXGIDeviceManager> m_manager;
    ComPtr<IMFTransform> m_encoder;
    ComPtr<ICodecAPI> m_codec;
    ComPtr<IMFMediaEventGenerator> m_events; // hardware encoders work asynchronously
    ComPtr<Events> m_listener;
    QByteArray m_header; // the parameter sets, for encoders that do not repeat them
    QSize m_size;
    qint64 m_time = 0;
};
