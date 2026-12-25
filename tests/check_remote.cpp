// Manual check, not part of ctest because it needs a screen: a slave for trying remote desktop with
// master and slave on one PC. It shows this PC's screen, but only prints the input it gets.
// Applied for real, the cursor would chase itself through the picture of its own screen. With a
// picture file it shows that instead, which also works while this PC is locked.
//
//   cmake --build --preset debug --target check_remote
//   build\Debug\check_remote.exe <port> <key> [picture.png]        (Qt's bin folder on PATH)

#include "net/SlaveSession.h"
#include "net/ViewServer.h"
#include "platform/win/ScreenShare.h"
#include "platform/win/Screens.h"
#include "platform/win/VideoEncoder.h"

#include <QCoreApplication>
#include <QImage>
#include <QThread>
#include <QTimer>

#include <memory>

#include <cstdio>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using floofy::SlaveSession;
using Microsoft::WRL::ComPtr;

namespace {

// Takes the place of ScreenShare: the same picture 60 times a second, as if it were the screen.
class PictureShare : public QObject
{
public:
    PictureShare(SlaveSession *session, const QImage &image)
        : m_size(image.size())
    {
        const QImage pixels = image.convertToFormat(QImage::Format_RGB32);
        ComPtr<IDXGIFactory1> factory;
        ComPtr<IDXGIAdapter> adapter;
        CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        factory->EnumAdapters(0, &adapter);
        m_device = D3D::createDevice(adapter.Get());
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = UINT(m_size.width());
        desc.Height = UINT(m_size.height());
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        const D3D11_SUBRESOURCE_DATA data = { pixels.constBits(), UINT(pixels.bytesPerLine()), 0 };
        m_device->CreateTexture2D(&desc, &data, &m_picture);

        session->setVideoThread(QThread::currentThread());
        connect(session, &SlaveSession::videoLinkReady, &server, &floofy::ViewServer::adopt);
        connect(session, &SlaveSession::masterChanged, &server, [this](bool connected) {
            if (!connected)
                server.stop();
        });
        connect(&server, &floofy::ViewServer::viewingChanged, this, [this](bool viewing) {
            m_requests = 0;
            if (viewing)
                server.sendState({ floofy::ScreenStatus::Showing, 0, 0, m_size.width(), m_size.height() });
        });
        connect(&server, &floofy::ViewServer::frameRequested, this, [this](bool keyFrame) {
            ++m_requests;
            m_keyFrame = m_keyFrame || keyFrame;
        });
        connect(&m_timer, &QTimer::timeout, this, &PictureShare::sendOne);
        m_timer.setTimerType(Qt::PreciseTimer);
        m_timer.start(16);
    }

    floofy::ViewServer server;

private:
    void sendOne()
    {
        if (m_requests <= 0 || (!m_encoder.isOpen() && !m_encoder.open(m_device.Get(), m_size, m_size, 0)))
            return;
        QList<VideoEncoder::Frame> frames;
        m_encoder.encode(m_picture.Get(), m_keyFrame, frames);
        m_requests -= int(frames.size());
        m_keyFrame = false;
        for (const VideoEncoder::Frame &frame : std::as_const(frames))
            server.sendFrame({ frame.key, 0, frame.data });
    }

    const QSize m_size;
    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11Texture2D> m_picture;
    VideoEncoder m_encoder;
    QTimer m_timer;
    int m_requests = 0;
    bool m_keyFrame = false;
};

} // namespace

int main(int argc, char **argv)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        std::printf("check_remote <port> <key> [picture.png]\n");
        return 1;
    }
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    SlaveSession session;
    std::unique_ptr<ScreenShare> share;
    std::unique_ptr<PictureShare> picture;
    if (argc > 3)
        picture.reset(new PictureShare(&session, QImage(QString::fromLocal8Bit(argv[3]))));
    else
        share.reset(new ScreenShare(&session));
    int moves = 0;
    const auto print = [&moves](const QString &text) {
        if (moves > 0)
            std::printf("  %d move(s)\n", moves);
        moves = 0;
        std::printf("%s\n", qPrintable(text));
    };
    QObject::connect(&session, &SlaveSession::listeningChanged, [&](bool listening, const QString &error) {
        print(listening ? "listening" : "cannot listen: " + error);
    });
    QObject::connect(&session, &SlaveSession::masterChanged, [&](bool connected) { print(connected ? "master connected" : "master gone"); });
    const auto printViewing = [&](bool viewing) { print(viewing ? "viewing" : "not viewing"); };
    if (share)
        QObject::connect(share.get(), &ScreenShare::viewingChanged, &app, printViewing);
    else
        QObject::connect(&picture->server, &floofy::ViewServer::viewingChanged, &app, printViewing);
    QObject::connect(&session, &SlaveSession::enter, [&](int x, int y) { print(QString("enter %1,%2").arg(x).arg(y)); });
    QObject::connect(&session, &SlaveSession::move, [&](int, int) { ++moves; });
    QObject::connect(&session, &SlaveSession::button, [&](int button, bool down, int x, int y) {
        print(QString("button %1 %2 at %3,%4").arg(button).arg(down ? "down" : "up").arg(x).arg(y));
    });
    QObject::connect(&session, &SlaveSession::wheel, [&](int delta, bool horizontal, int x, int y) {
        print(QString("wheel %1%2 at %3,%4").arg(delta).arg(horizontal ? " horizontal" : "").arg(x).arg(y));
    });
    QObject::connect(&session, &SlaveSession::key, [&](int scan, int vk, bool down, bool) {
        print(QString("key vk %1 scan %2 %3").arg(vk, 0, 16).arg(scan, 0, 16).arg(down ? "down" : "up"));
    });
    QObject::connect(&session, &SlaveSession::leave, [&] { print("leave"); });

    session.listen(quint16(std::atoi(argv[1])), floofy::deriveKey(QString::fromLocal8Bit(argv[2])), Screens::desktop().size(), 0);
    return app.exec();
}
