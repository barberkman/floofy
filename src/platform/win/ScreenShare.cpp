#include "ScreenShare.h"

#include "ScreenStreamer.h"
#include "net/SlaveSession.h"
#include "net/ViewServer.h"

using floofy::SlaveSession;
using floofy::ViewServer;

ScreenShare::ScreenShare(SlaveSession *session, QObject *parent)
    : QObject(parent)
    , m_server(new ViewServer)
    , m_streamer(new ScreenStreamer)
{
    m_thread.setObjectName("floofy-video");
    m_server->moveToThread(&m_thread);
    m_streamer->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_server, &QObject::deleteLater);
    connect(&m_thread, &QThread::finished, m_streamer, &QObject::deleteLater);

    session->setVideoThread(&m_thread);
    connect(session, &SlaveSession::videoLinkReady, m_server, &ViewServer::adopt);
    connect(session, &SlaveSession::masterChanged, m_server, [server = m_server](bool connected) {
        if (!connected)
            server->stop();
    });

    connect(m_server, &ViewServer::viewingChanged, m_streamer, [streamer = m_streamer](bool viewing) {
        viewing ? streamer->start() : streamer->stop();
    });
    connect(m_server, &ViewServer::viewingChanged, this, &ScreenShare::viewingChanged);
    connect(m_server, &ViewServer::frameRequested, m_streamer, &ScreenStreamer::request);
    connect(m_streamer, &ScreenStreamer::frame, m_server, &ViewServer::sendFrame);
    connect(m_streamer, &ScreenStreamer::stateChanged, m_server, &ViewServer::sendState);
    connect(m_streamer, &ScreenStreamer::cursorChanged, m_server, &ViewServer::sendCursor);
    m_thread.start(QThread::HighPriority);
}

ScreenShare::~ScreenShare()
{
    QMetaObject::invokeMethod(m_server, &ViewServer::stop);
    m_thread.quit();
    m_thread.wait();
}
