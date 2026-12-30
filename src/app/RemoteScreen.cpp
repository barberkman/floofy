#include "RemoteScreen.h"

#include "AppController.h"
#include "core/ViewSize.h"
#include "net/ViewClient.h"
#include "platform/RemotePicture.h"

#include <QCursor>
#include <QElapsedTimer>
#include <QPixmap>
#include <QQuickWindow>
#include <QScreen>

#include <optional>

using namespace floofy;

namespace {
// Changing displays takes the slave a moment, so it waits until the window has its final size.
constexpr int kViewDelayMs = 400;
}

static_assert(int(RemoteScreen::Showing) == ScreenStatus::Showing && int(RemoteScreen::Protected) == ScreenStatus::Protected
              && int(RemoteScreen::NoDisplay) == ScreenStatus::NoDisplay && int(RemoteScreen::Failed) == ScreenStatus::Failed);
static_assert(int(RemoteScreen::FitAlone) == ViewMode::FitAlone && int(RemoteScreen::FitBeside) == ViewMode::FitBeside
              && int(RemoteScreen::OwnScreen) == ViewMode::OwnScreen);
static_assert(int(RemoteScreen::DisplayUnknown) == floofy::DisplayStatus::Unknown
              && int(RemoteScreen::DisplayNotInstalled) == floofy::DisplayStatus::NotInstalled
              && int(RemoteScreen::DisplayOff) == floofy::DisplayStatus::Off
              && int(RemoteScreen::DisplayOn) == floofy::DisplayStatus::On
              && int(RemoteScreen::DisplayFailed) == floofy::DisplayStatus::Failed);

// Receives and decodes on the thread, and reports to the item. The item outlives the thread.
class RemoteScreen::Worker : public QObject
{
public:
    Worker(RemoteScreen *item, std::shared_ptr<RemotePicture> picture)
        : m_item(item)
        , m_picture(std::move(picture))
        , m_client(this)
    {
        connect(&m_client, &ViewClient::connectedChanged, this, [this](bool connected) {
            m_waitForKeyFrame = true;
            if (!connected)
                tell([](RemoteScreen *item) { item->setStatus(Connecting, item->m_screen); });
        });
        connect(&m_client, &ViewClient::frame, this, &Worker::onFrame);
        connect(&m_client, &ViewClient::stateChanged, this, [this](const ScreenState &state) {
            tell([state](RemoteScreen *item) {
                const QRect screen(state.x, state.y, state.width, state.height);
                item->setStatus(state.status >= Showing && state.status <= Failed ? Status(state.status) : Failed,
                                screen.isEmpty() ? item->m_screen : screen);
                item->setDisplayStatus(state.display <= DisplayFailed ? DisplayStatus(state.display) : DisplayFailed);
            });
        });
        connect(&m_client, &ViewClient::cursorChanged, this, [this](const CursorShape &cursor) {
            tell([visible = cursor.visible, image = QImage::fromData(cursor.png, "PNG"),
                  hot = QPoint(cursor.hotX, cursor.hotY)](RemoteScreen *item) { item->setCursorShape(visible, image, hot); });
        });
    }

    ~Worker() override { m_picture->close(); }

    void setSlave(const std::optional<SlaveConfig> &slave)
    {
        m_slave = slave;
        start();
    }
    // It is known where the picture will be shown.
    void setAttached()
    {
        m_attached = true;
        start();
    }
    void setPaused(bool paused) { m_client.setPaused(paused); }
    void setView(const ViewRequest &view) { m_client.setView(view); }
    void leave() { m_client.leave(); }

private:
    template <class Function> void tell(Function function)
    {
        QMetaObject::invokeMethod(m_item, [item = m_item, function] { function(item); }, Qt::QueuedConnection);
    }

    // Only once the picture is attached, as it must be decoded where it will be shown.
    void start()
    {
        m_client.stop();
        if (!m_slave || !m_attached)
            return;
        if (!m_picture->isOpen() && !m_picture->open())
            return tell([](RemoteScreen *item) { item->setStatus(Failed, item->m_screen); });
        m_client.connectTo(m_slave->address, m_slave->port, m_slave->key);
    }

    void onFrame(const VideoFrame &frame)
    {
        m_waitForKeyFrame = m_waitForKeyFrame && !frame.keyFrame;
        if (m_waitForKeyFrame)
            return m_client.next(false); // it is on its way
        QElapsedTimer timer;
        timer.start();
        int pictures = 0;
        if (!m_picture->decode(frame.data, pictures)) {
            m_waitForKeyFrame = true;
            if (!m_picture->open())
                return tell([](RemoteScreen *item) { item->setStatus(Failed, item->m_screen); });
            return m_client.next(true);
        }
        m_client.next(false);
        if (pictures > 0)
            tell([](RemoteScreen *item) { item->update(); });
        measure(frame.ageUs / 1000.0 + timer.nsecsElapsed() / 1e6);
    }

    void measure(double delayMs)
    {
        ++m_frames;
        m_delaySum += delayMs;
        if (m_second.isValid() && m_second.elapsed() < 1000)
            return;
        const int rate = m_second.isValid() ? int(qRound(m_frames * 1000.0 / double(m_second.elapsed()))) : 0;
        tell([rate, delay = m_delaySum / m_frames](RemoteScreen *item) {
            item->m_framesPerSecond = rate;
            item->m_delay = delay + AppController::instance()->roundTripMs(item->m_slaveId) / 2;
            emit item->measured();
        });
        m_frames = 0;
        m_delaySum = 0;
        m_second.start();
    }

    RemoteScreen *m_item;
    std::shared_ptr<RemotePicture> m_picture;
    ViewClient m_client;
    std::optional<SlaveConfig> m_slave;
    bool m_attached = false;
    bool m_waitForKeyFrame = true;
    QElapsedTimer m_second;
    int m_frames = 0;
    double m_delaySum = 0;
};

RemoteScreen::RemoteScreen(QQuickItem *parent)
    : QQuickItem(parent)
    , m_picture(std::make_shared<RemotePicture>())
    , m_worker(new Worker(this, m_picture))
{
    m_viewTimer.setSingleShot(true);
    m_viewTimer.setInterval(kViewDelayMs);
    connect(&m_viewTimer, &QTimer::timeout, this, &RemoteScreen::requestView);
    setFlag(ItemHasContents);
    setAcceptedMouseButtons(Qt::AllButtons);
    setAcceptHoverEvents(true);
    m_thread.setObjectName("floofy-view");
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start(QThread::HighPriority);
}

RemoteScreen::~RemoteScreen()
{
    setFocused(false);
    m_hovered = false;
    updateEntered();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->leave(); });
    m_thread.quit();
    m_thread.wait();
}

void RemoteScreen::componentComplete()
{
    QQuickItem::componentComplete();
    AppController *app = AppController::instance();
    connect(app, &AppController::slaveConnectedChanged, this, [this](int id, bool connected) {
        if (id == m_slaveId)
            follow(connected);
    });
    requestView(); // it has its size already, unless the window is just opening
    follow(true);
}

void RemoteScreen::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size())
        m_viewTimer.start();
}

void RemoteScreen::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange) // another monitor
        m_viewTimer.start();
}

QSize RemoteScreen::area() const
{
    const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
    return QSize(int(width() * ratio), int(height() * ratio));
}

// Tells the slave how to look, if that is news.
void RemoteScreen::requestView()
{
    // Hidden, the item may have any size. It asks when it is shown again.
    if (!isComponentComplete() || !window() || m_paused || area().isEmpty())
        return;
    const ViewRequest view = viewRequestFor(quint8(m_mode), area(), window()->effectiveDevicePixelRatio(),
                                            window()->screen() ? window()->screen()->refreshRate() : 60);
    if (m_view && m_view->mode == view.mode && m_view->width == view.width && m_view->height == view.height
        && m_view->scale == view.scale && m_view->refresh == view.refresh)
        return;
    m_view = view;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, view] { worker->setView(view); });
}

void RemoteScreen::setMode(Mode mode)
{
    if (mode == m_mode)
        return;
    m_mode = mode;
    requestView();
    emit modeChanged();
}

void RemoteScreen::setDisplayStatus(DisplayStatus status)
{
    if (status == m_displayStatus)
        return;
    m_displayStatus = status;
    emit displayStatusChanged();
}

void RemoteScreen::follow(bool connected)
{
    const std::optional<SlaveConfig> slave = connected ? AppController::instance()->connectedSlave(m_slaveId) : std::nullopt;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, slave] { worker->setSlave(slave); });
    if (!slave)
        setStatus(Connecting, m_screen);
    // A slave that is back knows nothing of what it was told before.
    m_entered = false;
    updateEntered();
    if (m_focused)
        AppController::instance()->setRemoteFocus(m_slaveId, slave.has_value());
}

void RemoteScreen::setPaused(bool paused)
{
    if (paused == m_paused)
        return;
    m_paused = paused;
    if (paused) {
        // It is hidden now, and Qt need not say that the cursor has left it.
        m_hovered = false;
        updateEntered();
    } else {
        m_viewTimer.start(); // the window may have another size than before
    }
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, paused] { worker->setPaused(paused); });
    emit pausedChanged();
}

void RemoteScreen::setFocused(bool focused)
{
    if (focused == m_focused)
        return;
    m_focused = focused;
    // The slave must expect input before the first key and until after the last one.
    if (focused)
        updateEntered();
    AppController::instance()->setRemoteFocus(m_slaveId, focused);
    if (!focused)
        updateEntered();
    emit focusedChanged();
}

void RemoteScreen::setStatus(Status status, const QRect &screen)
{
    if (status == m_status && screen == m_screen)
        return;
    const bool first = m_screen.isEmpty();
    m_status = status;
    m_screen = screen;
    if (first)
        m_pointer = screen.center();
    updateEntered();
    update();
    emit statusChanged();
}

void RemoteScreen::setCursorShape(bool visible, const QImage &image, const QPoint &hotSpot)
{
    if (!visible)
        setCursor(Qt::BlankCursor);
    else if (image.isNull())
        setCursor(Qt::ArrowCursor);
    else {
        QPixmap pixmap = QPixmap::fromImage(image);
        QPointF spot = hotSpot;
#ifdef Q_OS_MACOS // it takes the size in points
        const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
        pixmap.setDevicePixelRatio(ratio);
        spot /= ratio;
#endif
        setCursor(QCursor(pixmap, qRound(spot.x()), qRound(spot.y())));
    }
}

// Where the picture goes: in the middle, on whole pixels so it stays sharp. See pictureSizeIn().
QRectF RemoteScreen::pictureRect() const
{
    if (m_screen.isEmpty() || !window())
        return QRectF();
    const qreal ratio = window()->effectiveDevicePixelRatio();
    const QSize area = this->area();
    const QSize size = pictureSizeIn(area, m_screen.size());
    return QRectF((area.width() - size.width()) / 2 / ratio, (area.height() - size.height()) / 2 / ratio,
                  size.width() / ratio, size.height() / ratio);
}

QSGNode *RemoteScreen::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    if (!m_attached && m_picture->attach(window())) {
        m_attached = true;
        QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->setAttached(); });
    }
    bool again = false;
    QSGNode *node = m_picture->draw(old, window(), pictureRect(), again);
    if (again)
        QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
    return node;
}

// The position on the slave's screen under the cursor.
void RemoteScreen::pointerAt(const QPointF &position)
{
    const QRectF picture = pictureRect();
    if (!picture.isEmpty()) {
        const int x = int((position.x() - picture.x()) * m_screen.width() / picture.width());
        const int y = int((position.y() - picture.y()) * m_screen.height() / picture.height());
        m_pointer = m_screen.topLeft() + QPoint(qBound(0, x, m_screen.width() - 1), qBound(0, y, m_screen.height() - 1));
    }
    const bool atTopEdge = position.y() < 2;
    if (atTopEdge != m_atTopEdge) {
        m_atTopEdge = atTopEdge;
        emit atTopEdgeChanged();
    }
}

// Tells the slave when input is about to come and when it is over. It is while the cursor is on
// the picture or this item has the keyboard.
void RemoteScreen::updateEntered()
{
    const bool entered = (m_hovered || m_focused) && !m_screen.isEmpty()
        && AppController::instance()->connectedSlave(m_slaveId).has_value();
    if (entered == m_entered)
        return;
    m_entered = entered;
    OutEvent event;
    event.type = entered ? OutEvent::Enter : OutEvent::Leave;
    event.target = m_slaveId;
    event.x = m_pointer.x();
    event.y = m_pointer.y();
    AppController::instance()->sendInput(event);
}

void RemoteScreen::send(OutEvent event)
{
    if (!m_entered)
        return;
    event.target = m_slaveId;
    event.x = m_pointer.x();
    event.y = m_pointer.y();
    AppController::instance()->sendInput(event);
}

void RemoteScreen::hoverEnterEvent(QHoverEvent *event)
{
    pointerAt(event->position());
    m_hovered = true;
    updateEntered();
    send(OutEvent()); // it may have been entered before, elsewhere
}

void RemoteScreen::hoverMoveEvent(QHoverEvent *event)
{
    pointerAt(event->position());
    send(OutEvent());
}

void RemoteScreen::hoverLeaveEvent(QHoverEvent *)
{
    m_hovered = false;
    if (m_atTopEdge) {
        m_atTopEdge = false;
        emit atTopEdgeChanged();
    }
    updateEntered();
}

void RemoteScreen::sendButton(Qt::MouseButton button, bool down)
{
    OutEvent event;
    event.type = OutEvent::Button;
    event.down = down;
    switch (button) {
    case Qt::LeftButton: event.button = Button::Left; break;
    case Qt::RightButton: event.button = Button::Right; break;
    case Qt::MiddleButton: event.button = Button::Middle; break;
    case Qt::BackButton: event.button = Button::X1; break;
    case Qt::ForwardButton: event.button = Button::X2; break;
    default: return;
    }
    send(event);
}

void RemoteScreen::mousePressEvent(QMouseEvent *event)
{
    forceActiveFocus(Qt::MouseFocusReason);
    pointerAt(event->position());
    sendButton(event->button(), true);
}

void RemoteScreen::mouseMoveEvent(QMouseEvent *event)
{
    pointerAt(event->position());
    send(OutEvent());
}

void RemoteScreen::mouseReleaseEvent(QMouseEvent *event)
{
    pointerAt(event->position());
    sendButton(event->button(), false);
}

// Comes on top of the second press; the slave recognises double clicks by itself.
void RemoteScreen::mouseDoubleClickEvent(QMouseEvent *event)
{
    event->accept();
}

void RemoteScreen::wheelEvent(QWheelEvent *event)
{
    pointerAt(event->position());
    OutEvent wheel;
    wheel.type = OutEvent::Wheel;
    if (event->angleDelta().y() != 0) {
        wheel.delta = qint16(event->angleDelta().y());
        send(wheel);
    }
    if (event->angleDelta().x() != 0) {
        wheel.horizontal = true;
        wheel.delta = qint16(-event->angleDelta().x()); // Qt counts the other way round than Windows
        send(wheel);
    }
}
