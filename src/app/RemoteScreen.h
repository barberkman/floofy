#pragma once

#include "core/OutQueue.h"
#include "core/Protocol.h"

#include <QImage>
#include <QQuickItem>
#include <QThread>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>

// Shows the screen of a remote desktop slave and sends it the mouse, and the keyboard while it has
// the focus. The picture arrives and is decoded on a thread of its own.
class RemoteScreen : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(int slaveId MEMBER m_slaveId NOTIFY slaveIdChanged REQUIRED) // does not change later
    // No new pictures, for while it cannot be seen; the slave then stops making them.
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
    // The keyboard goes to the slave. A click on the picture gives this item the active focus.
    Q_PROPERTY(bool focused READ focused WRITE setFocused NOTIFY focusedChanged)
    // What the slave's desktop looks like meanwhile.
    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    // Of the virtual display, which the Fit modes need.
    Q_PROPERTY(DisplayStatus displayStatus READ displayStatus NOTIFY displayStatusChanged)
    Q_PROPERTY(QSize screenSize READ screenSize NOTIFY statusChanged) // the slave's main display
    Q_PROPERTY(int framesPerSecond READ framesPerSecond NOTIFY measured)
    // From the slave's screen to a picture here, in ms, without the time to show it.
    Q_PROPERTY(double delay READ delay NOTIFY measured)
    // The cursor touches the top edge of this item.
    Q_PROPERTY(bool atTopEdge READ atTopEdge NOTIFY atTopEdgeChanged)

public:
    // The order follows floofy::ScreenStatus.
    enum Status { Connecting, Showing, Protected, NoDisplay, Failed };
    Q_ENUM(Status)
    // The order follows floofy::ViewMode, SlaveEntry::viewMode and the choices in SlaveDialog.qml.
    // FitAlone: as large as this item, with the slave's own monitors off. FitBeside: the same, but
    // they stay on. OwnScreen: as it is.
    enum Mode { FitAlone, FitBeside, OwnScreen };
    Q_ENUM(Mode)
    // The order follows floofy::DisplayStatus.
    enum DisplayStatus { DisplayUnknown, DisplayNotInstalled, DisplayOff, DisplayOn, DisplayFailed };
    Q_ENUM(DisplayStatus)

    explicit RemoteScreen(QQuickItem *parent = nullptr);
    ~RemoteScreen() override;

    bool paused() const { return m_paused; }
    void setPaused(bool paused);
    bool focused() const { return m_focused; }
    void setFocused(bool focused);
    Mode mode() const { return m_mode; }
    void setMode(Mode mode);
    Status status() const { return m_status; }
    DisplayStatus displayStatus() const { return m_displayStatus; }
    QSize screenSize() const { return m_screen.size(); }
    int framesPerSecond() const { return m_framesPerSecond; }
    double delay() const { return m_delay; }
    bool atTopEdge() const { return m_atTopEdge; }

signals:
    void slaveIdChanged();
    void pausedChanged();
    void focusedChanged();
    void modeChanged();
    void displayStatusChanged();
    void statusChanged();
    void measured();
    void atTopEdgeChanged();

protected:
    void componentComplete() override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *data) override;
    void hoverEnterEvent(QHoverEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    class Worker;
    struct SharedPicture;

    void follow(bool connected);
    void setStatus(Status status, const QRect &screen);
    void setDisplayStatus(DisplayStatus status);
    QSize area() const; // in pixels of this PC's screen
    void requestView();
    void setCursorShape(bool visible, const QImage &image, const QPoint &hotSpot);
    QRectF pictureRect() const;
    void pointerAt(const QPointF &position);
    void updateEntered();
    void send(floofy::OutEvent event);
    void sendButton(Qt::MouseButton button, bool down);

    int m_slaveId = 0;
    bool m_paused = false;
    bool m_focused = false;
    Mode m_mode = OwnScreen;
    DisplayStatus m_displayStatus = DisplayUnknown;
    QTimer m_viewTimer; // until the item has kept its size for a moment
    std::optional<floofy::ViewRequest> m_view; // what the slave was asked for last
    Status m_status = Connecting;
    QRect m_screen; // the slave's main display, relative to its desktop's top-left
    int m_framesPerSecond = 0;
    double m_delay = 0;
    bool m_atTopEdge = false;

    bool m_hovered = false;
    bool m_entered = false; // the slave was told that input is coming
    QPoint m_pointer;       // the cursor on the slave

    std::shared_ptr<SharedPicture> m_picture; // the thread's newest picture, for the render thread
    bool m_adapterKnown = false;              // render thread
    QThread m_thread;
    Worker *m_worker; // lives on the thread
};
