#include "ViewServer.h"

#include <QSysInfo>

namespace floofy {

void ViewServer::adopt(Link *link)
{
    stop();
    m_link = link;
    link->setParent(this);
    connect(link, &Link::received, this, &ViewServer::onMessage);
    connect(link, &Link::failed, this, &ViewServer::stop);
    if (!link->isReady())
        return stop(); // it died on the way here
    link->send(Hello{ Role::Slave, QSysInfo::machineHostName() });
    link->resume();
}

void ViewServer::stop()
{
    if (m_link) {
        m_link->disconnect(this);
        m_link->close();
        m_link->deleteLater();
        m_link = nullptr;
    }
    if (m_viewing) {
        m_viewing = false;
        emit viewingChanged(false);
    }
}

void ViewServer::onMessage(const Message &message)
{
    if (std::holds_alternative<Hello>(message)) {
        if (m_viewing)
            return;
        m_viewing = true;
        emit viewingChanged(true);
    } else if (const FrameRequest *request = std::get_if<FrameRequest>(&message)) {
        if (m_viewing)
            emit frameRequested(request->keyFrame);
    }
}

void ViewServer::sendFrame(const VideoFrame &frame)
{
    if (m_viewing)
        m_link->send(frame);
}

void ViewServer::sendState(const ScreenState &state)
{
    if (m_viewing)
        m_link->send(state);
}

void ViewServer::sendCursor(const CursorShape &cursor)
{
    if (m_viewing)
        m_link->send(cursor);
}

} // namespace floofy
