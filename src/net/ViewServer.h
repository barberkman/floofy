#pragma once

#include "Link.h"

namespace floofy {

// The slave's end of the video connection: passes the master's requests for frames on, and the
// frames back. Whoever makes them sends exactly one per request. Lives on the video thread.
class ViewServer : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    bool isViewing() const { return m_viewing; }

public slots:
    void adopt(floofy::Link *link); // see SlaveSession::videoLinkReady(); replaces an earlier one
    void stop();

    void sendFrame(const floofy::VideoFrame &frame);
    void sendState(const floofy::ScreenState &state);
    void sendCursor(const floofy::CursorShape &cursor);
    void setDisplay(quint8 status); // a DisplayStatus, which goes along with the screen's state

signals:
    void viewingChanged(bool viewing);
    void frameRequested(bool keyFrame);
    // Within what a display can be. The connection may be over right after: see ViewMode::Closed.
    void viewRequested(const floofy::ViewRequest &view);

private:
    void onMessage(const Message &message);

    Link *m_link = nullptr;
    bool m_viewing = false; // the master said hello
    ScreenState m_state;    // the last one sent to it; status 0: none yet
    quint8 m_display = DisplayStatus::Unknown;
};

} // namespace floofy
