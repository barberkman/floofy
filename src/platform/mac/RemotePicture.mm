#include "platform/RemotePicture.h"

#include "VideoDecoder.h"

#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGRendererInterface>
#include <QSGTexture>

#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>

#include <mutex>
#include <optional>

namespace {

// Draws a copy of the newest picture, as only the copy can have the reduced versions. Lives on the
// render thread, with the window's graphics device.
class PictureNode : public QSGNode
{
public:
    PictureNode(QQuickWindow *window, id<MTLDevice> device, id<MTLCommandQueue> queue)
        : m_window(window)
        , m_device(device)
        , m_queue(queue)
        , m_image(window->createImageNode())
    {
        m_image->setFiltering(QSGTexture::Linear);
        CVMetalTextureCacheCreate(nullptr, nullptr, device, nullptr, m_cache.out());
    }
    ~PictureNode() override
    {
        if (!m_image->parent())
            delete m_image; // never shown, so not a child yet
    }

    // False when there is nothing to show yet, and this cannot be shown.
    bool update(CVPixelBufferRef picture, quint64 serial, const QRectF &rect, qreal devicePixelRatio)
    {
        const QSize size(int(CVPixelBufferGetWidth(picture)), int(CVPixelBufferGetHeight(picture)));
        if (size != m_size && !open(size))
            return m_copy != nil;
        // Below half its size, filtering alone would skip pixels; the reduced versions of the picture
        // (mipmaps) have them all. Above that they would only blur it.
        const bool reduced = rect.width() * devicePixelRatio < size.width() / 2.0;
        if (serial != m_serial || (reduced && m_reducedSerial != serial))
            copy(picture, serial, reduced);
        m_image->setTexture(reduced ? m_reduced.get() : m_plain.get());
        m_image->setMipmapFiltering(reduced ? QSGTexture::Linear : QSGTexture::None);
        m_image->setRect(rect);
        return true;
    }

private:
    bool open(const QSize &size)
    {
        MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                        width:NSUInteger(size.width())
                                                                                       height:NSUInteger(size.height())
                                                                                    mipmapped:YES];
        desc.usage = MTLTextureUsageShaderRead;
        desc.storageMode = MTLStorageModePrivate;
        id<MTLTexture> copy = [m_device newTextureWithDescriptor:desc];
        if (!copy)
            return false;
        std::unique_ptr<QSGTexture> plain(QNativeInterface::QSGMetalTexture::fromNative(copy, m_window, size));
        std::unique_ptr<QSGTexture> reduced(QNativeInterface::QSGMetalTexture::fromNative(copy, m_window, size,
                                                                                          QQuickWindow::TextureHasMipmaps));
        if (!plain || !reduced)
            return false;
        m_image->setTexture(plain.get()); // before the old ones go
        if (!m_image->parent())
            appendChildNode(m_image);
        m_plain = std::move(plain);
        m_reduced = std::move(reduced);
        m_copy = copy;
        m_size = size;
        m_serial = m_reducedSerial = 0;
        return true;
    }

    // Goes to the graphics card before what Qt is about to draw, on the same queue.
    void copy(CVPixelBufferRef picture, quint64 serial, bool reduce)
    {
        CfPtr<CVMetalTextureRef> from;
        if (CVMetalTextureCacheCreateTextureFromImage(nullptr, m_cache.get(), picture, nullptr, MTLPixelFormatBGRA8Unorm,
                                                      size_t(m_size.width()), size_t(m_size.height()), 0, from.out()) != kCVReturnSuccess)
            return;
        id<MTLCommandBuffer> commands = [m_queue commandBuffer];
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        [blit copyFromTexture:CVMetalTextureGetTexture(from.get()) sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(NSUInteger(m_size.width()), NSUInteger(m_size.height()), 1)
                    toTexture:m_copy destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
        if (reduce)
            [blit generateMipmapsForTexture:m_copy];
        [blit endEncoding];
        const auto keep = CfPtr<CVPixelBufferRef>::shared(picture);
        [commands addCompletedHandler:^(id<MTLCommandBuffer>) { (void) keep, (void) from; }]; // both in use until then
        [commands commit];
        CVMetalTextureCacheFlush(m_cache.get(), 0);
        m_serial = serial;
        if (reduce)
            m_reducedSerial = serial;
        m_image->markDirty(DirtyMaterial);
    }

    QQuickWindow *m_window;
    id<MTLDevice> m_device;
    id<MTLCommandQueue> m_queue;
    QSGImageNode *m_image; // a child once it has a texture
    CfPtr<CVMetalTextureCacheRef> m_cache;
    // The same texture with and without its mipmaps: Qt does not let one be used both ways.
    std::unique_ptr<QSGTexture> m_plain;
    std::unique_ptr<QSGTexture> m_reduced;
    id<MTLTexture> m_copy = nil;
    QSize m_size;
    quint64 m_serial = 0;
    quint64 m_reducedSerial = 0; // the picture the mipmaps were made of
};

} // namespace

struct RemotePicture::Private
{
    std::optional<VideoDecoder> decoder; // the view's thread; there while it is open

    std::mutex mutex; // guards the rest
    CfPtr<CVPixelBufferRef> picture;
    quint64 serial = 0; // counts the pictures
};

RemotePicture::RemotePicture()
    : d(std::make_unique<Private>())
{
}

RemotePicture::~RemotePicture() = default;

// The decoder opens by itself with the first key frame, which has the size.
bool RemotePicture::open()
{
    d->decoder.emplace();
    return true;
}

bool RemotePicture::isOpen() const
{
    return d->decoder.has_value();
}

void RemotePicture::close()
{
    d->decoder.reset();
}

bool RemotePicture::decode(const QByteArray &data, int &pictures)
{
    pictures = 0;
    @autoreleasepool {
        if (!d->decoder || !d->decoder->decode(data, pictures))
            return false;
    }
    if (pictures > 0) {
        std::lock_guard<std::mutex> lock(d->mutex);
        d->picture = d->decoder->picture();
        ++d->serial;
    }
    return true;
}

bool RemotePicture::attach(QQuickWindow *window)
{
    return window->rendererInterface()->graphicsApi() == QSGRendererInterface::Metal;
}

QSGNode *RemotePicture::draw(QSGNode *old, QQuickWindow *window, const QRectF &rect, bool &)
{
    auto *node = static_cast<PictureNode *>(old);
    const QSGRendererInterface *renderer = window->rendererInterface();
    if (renderer->graphicsApi() != QSGRendererInterface::Metal)
        return nullptr;
    auto device = (__bridge id<MTLDevice>) renderer->getResource(window, QSGRendererInterface::DeviceResource);
    auto queue = (__bridge id<MTLCommandQueue>) renderer->getResource(window, QSGRendererInterface::CommandQueueResource);
    if (!device || !queue)
        return node;

    CfPtr<CVPixelBufferRef> picture;
    quint64 serial = 0;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        picture = d->picture;
        serial = d->serial;
    }
    if (!picture || rect.isEmpty()) {
        delete node;
        return nullptr;
    }
    @autoreleasepool {
        if (!node)
            node = new PictureNode(window, device, queue);
        if (!node->update(picture.get(), serial, rect, window->effectiveDevicePixelRatio())) {
            delete node;
            return nullptr;
        }
    }
    return node;
}
