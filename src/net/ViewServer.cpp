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
        m_state = ScreenState();
        emit viewingChanged(true);
    } else if (const FrameRequest *request = std::get_if<FrameRequest>(&message)) {
        if (m_viewing)
            emit frameRequested(request->keyFrame);
    } else if (const ViewRequest *view = std::get_if<ViewRequest>(&message)) {
        if (!m_viewing || view->mode > ViewMode::Closed)
            return;
        ViewRequest wanted = *view;
        wanted.width = qBound(640, wanted.width, 8192);
        wanted.height = qBound(480, wanted.height, 8192);
        wanted.scale = qBound<quint16>(100, wanted.scale, 500);
        wanted.refresh = qBound<quint16>(24, wanted.refresh, 240);
        emit viewRequested(wanted);
        if (wanted.mode == ViewMode::Closed)
            stop();
    }
}

void ViewServer::sendFrame(const VideoFrame &frame)
{
    if (m_viewing)
        m_link->send(frame);
}

void ViewServer::sendState(const ScreenState &state)
{
    if (!m_viewing)
        return;
    m_state = state;
    m_state.display = m_display;
    m_link->send(m_state);
}

void ViewServer::setDisplay(quint8 status)
{
    if (status == m_display)
        return;
    m_display = status;
    if (m_state.status != 0)
        sendState(m_state);
}

void ViewServer::sendCursor(const CursorShape &cursor)
{
    if (m_viewing)
        m_link->send(cursor);
}

} // namespace floofy
