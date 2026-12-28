#include "RemoteScreen.h"

#include "AppController.h"
#include "core/ViewSize.h"
#include "net/ViewClient.h"
#include "platform/win/VideoDecoder.h"

#include <QCursor>
#include <QElapsedTimer>
#include <QPixmap>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSGImageNode>
#include <QScreen>

#include <mutex>
#include <optional>

using namespace floofy;
using Microsoft::WRL::ComPtr;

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

// The decoder's texture, as the render thread gets to see it.
struct RemoteScreen::SharedPicture
{
    std::mutex mutex;
    ComPtr<ID3D11Texture2D> texture; // keeps the handle valid
    HANDLE handle = nullptr;
    QSize size;
    quint64 serial = 0; // counts the pictures
};

// Receives and decodes on the thread, and reports to the item. The item outlives the thread.
class RemoteScreen::Worker : public QObject
{
public:
    Worker(RemoteScreen *item, std::shared_ptr<SharedPicture> picture)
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

    void setSlave(const std::optional<SlaveConfig> &slave)
    {
        m_slave = slave;
        start();
    }
    void setAdapter(const LUID &adapter)
    {
        m_adapter = adapter;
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

    // Only once it is known where the picture will be shown, as it must be decoded there.
    void start()
    {
        m_client.stop();
        if (!m_slave || !m_adapter)
            return;
        if (!m_decoder.isOpen() && !m_decoder.open(*m_adapter))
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
        if (!m_decoder.decode(frame.data, pictures)) {
            m_waitForKeyFrame = true;
            if (!m_decoder.open(*m_adapter))
                return tell([](RemoteScreen *item) { item->setStatus(Failed, item->m_screen); });
            return m_client.next(true);
        }
        m_client.next(false);
        if (pictures > 0) {
            {
                std::lock_guard<std::mutex> lock(m_picture->mutex);
                m_picture->texture = m_decoder.picture();
                m_picture->handle = m_decoder.sharedHandle();
                m_picture->size = m_decoder.size();
                ++m_picture->serial;
            }
            tell([](RemoteScreen *item) { item->update(); });
        }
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
    std::shared_ptr<SharedPicture> m_picture;
    ViewClient m_client;
    VideoDecoder m_decoder;
    std::optional<SlaveConfig> m_slave;
    std::optional<LUID> m_adapter;
    bool m_waitForKeyFrame = true;
    QElapsedTimer m_second;
    int m_frames = 0;
    double m_delaySum = 0;
};

namespace {

// Draws a copy of the newest picture: the decoder is already busy with the next one. Lives on the
// render thread, with the window's graphics device.
class PictureNode : public QSGNode
{
public:
    explicit PictureNode(QQuickWindow *window)
        : m_window(window)
        , m_image(window->createImageNode())
    {
        m_image->setFiltering(QSGTexture::Linear);
    }

    bool open(ID3D11Device *device, HANDLE handle, const QSize &size)
    {
        ComPtr<ID3D11Texture2D> shared;
        ComPtr<IDXGIKeyedMutex> mutex;
        if (FAILED(device->OpenSharedResource(handle, IID_PPV_ARGS(&shared))) || FAILED(shared.As(&mutex)))
            return false;
        D3D11_TEXTURE2D_DESC desc = {};
        shared->GetDesc(&desc);
        desc.MipLevels = 0; // all of them
        desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> copy;
        ComPtr<ID3D11ShaderResourceView> view;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &copy)) || FAILED(device->CreateShaderResourceView(copy.Get(), nullptr, &view)))
            return false;
        std::unique_ptr<QSGTexture> plain(QNativeInterface::QSGD3D11Texture::fromNative(copy.Get(), m_window, size));
        std::unique_ptr<QSGTexture> reduced(QNativeInterface::QSGD3D11Texture::fromNative(copy.Get(), m_window, size,
                                                                                          QQuickWindow::TextureHasMipmaps));
        m_image->setTexture(plain.get()); // before the old ones go
        if (!m_image->parent())
            appendChildNode(m_image);
        m_plain = std::move(plain);
        m_reduced = std::move(reduced);
        m_shared = shared;
        m_mutex = mutex;
        m_copy = copy;
        m_view = view;
        m_handle = handle;
        m_size = size;
        m_serial = m_reducedSerial = 0;
        return true;
    }
    ~PictureNode() override
    {
        if (!m_image->parent())
            delete m_image; // never shown, so not a child yet
    }

    bool shows(HANDLE handle, const QSize &size) const { return m_handle == handle && m_size == size; }

    // False when the decoder is writing just now.
    bool copy(ID3D11DeviceContext *context, quint64 serial)
    {
        if (serial == m_serial)
            return true;
        if (m_mutex->AcquireSync(0, 10) != S_OK)
            return false;
        context->CopySubresourceRegion(m_copy.Get(), 0, 0, 0, 0, m_shared.Get(), 0, nullptr);
        m_mutex->ReleaseSync(0);
        m_serial = serial;
        m_image->markDirty(DirtyMaterial);
        return true;
    }

    // Where to draw it. Below half its size, filtering alone would skip pixels; the reduced versions
    // of the picture (mipmaps) have them all. Above that they would only blur it.
    void place(ID3D11DeviceContext *context, const QRectF &rect, qreal devicePixelRatio)
    {
        const bool reduced = rect.width() * devicePixelRatio < m_size.width() / 2.0;
        if (reduced && m_reducedSerial != m_serial) {
            context->GenerateMips(m_view.Get());
            m_reducedSerial = m_serial;
        }
        m_image->setTexture(reduced ? m_reduced.get() : m_plain.get());
        m_image->setMipmapFiltering(reduced ? QSGTexture::Linear : QSGTexture::None);
        m_image->setRect(rect);
    }

private:
    QQuickWindow *m_window;
    QSGImageNode *m_image; // a child once it has a texture
    // The same texture with and without its mipmaps: Qt does not let one be used both ways.
    std::unique_ptr<QSGTexture> m_plain;
    std::unique_ptr<QSGTexture> m_reduced;
    ComPtr<ID3D11Texture2D> m_shared;
    ComPtr<IDXGIKeyedMutex> m_mutex;
    ComPtr<ID3D11Texture2D> m_copy;
    ComPtr<ID3D11ShaderResourceView> m_view;
    HANDLE m_handle = nullptr;
    QSize m_size;
    quint64 m_serial = 0;
    quint64 m_reducedSerial = 0; // the picture the mipmaps were made of
};

} // namespace

RemoteScreen::RemoteScreen(QQuickItem *parent)
    : QQuickItem(parent)
    , m_picture(std::make_shared<SharedPicture>())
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
    else
        setCursor(QCursor(QPixmap::fromImage(image), hotSpot.x(), hotSpot.y()));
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
    auto *node = static_cast<PictureNode *>(old);
    const QSGRendererInterface *renderer = window()->rendererInterface();
    if (renderer->graphicsApi() != QSGRendererInterface::Direct3D11)
        return nullptr;
    auto *device = static_cast<ID3D11Device *>(renderer->getResource(window(), QSGRendererInterface::DeviceResource));
    auto *context = static_cast<ID3D11DeviceContext *>(renderer->getResource(window(), QSGRendererInterface::DeviceContextResource));
    if (!device || !context)
        return node;
    if (!m_adapterKnown) {
        m_adapterKnown = true;
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, adapter = D3D::adapterOf(device)] { worker->setAdapter(adapter); });
    }

    std::lock_guard<std::mutex> lock(m_picture->mutex);
    if (!m_picture->texture || m_screen.isEmpty()) {
        delete node;
        return nullptr;
    }
    const bool fresh = !node;
    if (fresh)
        node = new PictureNode(window());
    if (!node->shows(m_picture->handle, m_picture->size) && !node->open(device, m_picture->handle, m_picture->size)) {
        if (fresh) {
            delete node;
            return nullptr;
        }
        return node; // the next picture tries again
    }
    if (!node->copy(context, m_picture->serial))
        QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection); // the decoder has it just now
    node->place(context, pictureRect(), window()->effectiveDevicePixelRatio());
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
