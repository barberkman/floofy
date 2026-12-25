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

signals:
    void viewingChanged(bool viewing);
    void frameRequested(bool keyFrame);

private:
    void onMessage(const Message &message);

    Link *m_link = nullptr;
    bool m_viewing = false; // the master said hello
};

} // namespace floofy
