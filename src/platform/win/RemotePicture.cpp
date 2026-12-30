#include "platform/RemotePicture.h"

#include "VideoDecoder.h"

#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGRendererInterface>

#include <mutex>
#include <optional>

using Microsoft::WRL::ComPtr;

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

struct RemotePicture::Private
{
    std::optional<VideoDecoder> decoder; // the view's thread

    std::mutex mutex; // guards the rest
    std::optional<LUID> adapter;
    // The decoder's texture, as the render thread gets to see it.
    ComPtr<ID3D11Texture2D> texture; // keeps the handle valid
    HANDLE handle = nullptr;
    QSize size;
    quint64 serial = 0; // counts the pictures
};

RemotePicture::RemotePicture()
    : d(std::make_unique<Private>())
{
}

RemotePicture::~RemotePicture() = default;

bool RemotePicture::open()
{
    std::optional<LUID> adapter;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        adapter = d->adapter;
    }
    if (!d->decoder)
        d->decoder.emplace();
    return adapter && d->decoder->open(*adapter);
}

bool RemotePicture::isOpen() const
{
    return d->decoder && d->decoder->isOpen();
}

void RemotePicture::close()
{
    d->decoder.reset();
}

bool RemotePicture::decode(const QByteArray &data, int &pictures)
{
    pictures = 0;
    if (!d->decoder || !d->decoder->decode(data, pictures))
        return false;
    if (pictures > 0) {
        std::lock_guard<std::mutex> lock(d->mutex);
        d->texture = d->decoder->picture();
        d->handle = d->decoder->sharedHandle();
        d->size = d->decoder->size();
        ++d->serial;
    }
    return true;
}

bool RemotePicture::attach(QQuickWindow *window)
{
    const QSGRendererInterface *renderer = window->rendererInterface();
    if (renderer->graphicsApi() != QSGRendererInterface::Direct3D11)
        return false;
    auto *device = static_cast<ID3D11Device *>(renderer->getResource(window, QSGRendererInterface::DeviceResource));
    if (!device)
        return false;
    std::lock_guard<std::mutex> lock(d->mutex);
    d->adapter = D3D::adapterOf(device);
    return true;
}

QSGNode *RemotePicture::draw(QSGNode *old, QQuickWindow *window, const QRectF &rect, bool &again)
{
    auto *node = static_cast<PictureNode *>(old);
    const QSGRendererInterface *renderer = window->rendererInterface();
    if (renderer->graphicsApi() != QSGRendererInterface::Direct3D11)
        return nullptr;
    auto *device = static_cast<ID3D11Device *>(renderer->getResource(window, QSGRendererInterface::DeviceResource));
    auto *context = static_cast<ID3D11DeviceContext *>(renderer->getResource(window, QSGRendererInterface::DeviceContextResource));
    if (!device || !context)
        return node;

    std::lock_guard<std::mutex> lock(d->mutex);
    if (!d->texture || rect.isEmpty()) {
        delete node;
        return nullptr;
    }
    const bool fresh = !node;
    if (fresh)
        node = new PictureNode(window);
    if (!node->shows(d->handle, d->size) && !node->open(device, d->handle, d->size)) {
        if (fresh) {
            delete node;
            return nullptr;
        }
        return node; // the next picture tries again
    }
    again = !node->copy(context, d->serial); // the decoder has it just now
    node->place(context, rect, window->effectiveDevicePixelRatio());
    return node;
}
