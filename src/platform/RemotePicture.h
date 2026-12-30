#pragma once

#include <QByteArray>
#include <QRectF>

#include <memory>

class QQuickWindow;
class QSGNode;

// The picture of a slave's screen: decoded on the view's thread and drawn on the render thread,
// both on the graphics card that shows the window.
class RemotePicture
{
public:
    RemotePicture();
    ~RemotePicture();

    // On the view's thread. open() needs attach() to have succeeded; it also starts afresh when
    // decode() has failed. close() comes last, on that same thread.
    bool open();
    bool isOpen() const;
    void close();
    // Decodes one frame. pictures: how many came out of it, normally one. False when the stream
    // cannot be decoded; open again and go on with a key frame.
    bool decode(const QByteArray &data, int &pictures);

    // On the render thread, from QQuickItem::updatePaintNode(). Looks up the window's graphics card;
    // false while it is not known.
    bool attach(QQuickWindow *window);
    // The node that shows the newest picture in that rectangle, or null when there is none. old: the
    // one from last time. again: the newest picture was not available just now, so draw again.
    QSGNode *draw(QSGNode *old, QQuickWindow *window, const QRectF &rect, bool &again);

private:
    struct Private;
    std::unique_ptr<Private> d; // keeps the system's headers out of this one
};
