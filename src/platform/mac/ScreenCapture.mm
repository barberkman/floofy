#include "ScreenCapture.h"

#include "Displays.h"
#include "LockScreen.h"
#include "VideoEncoder.h"
#include "platform/Screens.h"

#import <AppKit/AppKit.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace {

constexpr int kFps = 60;
constexpr int kAnswerSeconds = 3; // ScreenCaptureKit that takes longer than this has failed
constexpr int kCursorMs = 30;     // between two looks at the cursor
constexpr int kAwakeMs = 5000;    // between two looks at whether the display is about to go to sleep
constexpr int kQueue = 6;         // pictures on the way: the newest one here, and those in the encoder

QSize pixelsOf(CGDirectDisplayID display)
{
    const CfPtr<CGDisplayModeRef> mode(CGDisplayCopyDisplayMode(display));
    return mode ? QSize(int(CGDisplayModeGetPixelWidth(mode.get())), int(CGDisplayModeGetPixelHeight(mode.get()))) : QSize();
}

// Runs something that answers later, and waits for that. False when it takes too long.
bool await(void (^start)(dispatch_block_t done))
{
    dispatch_semaphore_t answered = dispatch_semaphore_create(0);
    start(^{ dispatch_semaphore_signal(answered); });
    return dispatch_semaphore_wait(answered, dispatch_time(DISPATCH_TIME_NOW, kAnswerSeconds * int64_t(NSEC_PER_SEC))) == 0;
}

// In pixels of the main display, so that it is as large on the master as it is here.
QImage imageOf(NSCursor *cursor)
{
    const double scale = Displays::state().scale;
    const NSSize size = cursor.image.size;
    QImage image(qRound(size.width * scale), qRound(size.height * scale), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return image;
    image.fill(Qt::transparent);
    const CfPtr<CGColorSpaceRef> colors(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
    const CfPtr<CGContextRef> context(CGBitmapContextCreate(image.bits(), size_t(image.width()), size_t(image.height()), 8, size_t(image.bytesPerLine()),
                                                            colors.get(), uint32_t(kCGImageAlphaPremultipliedFirst) | uint32_t(kCGBitmapByteOrder32Little)));
    NSRect rect = NSMakeRect(0, 0, image.width(), image.height());
    const CGImageRef picture = [cursor.image CGImageForProposedRect:&rect context:nil hints:nil];
    if (!context || !picture)
        return QImage();
    CGContextDrawImage(context.get(), CGRectMake(0, 0, image.width(), image.height()), picture);
    return image.convertToFormat(QImage::Format_ARGB32);
}

} // namespace

// What ScreenCaptureKit's threads leave for next().
struct ScreenCapture::Stream
{
    std::mutex mutex;
    std::condition_variable wake;
    CfPtr<CVPixelBufferRef> picture; // not taken yet
    quint64 presentedAt = 0;
    bool ended = false;

    SCStream *stream = nil;
    id output = nil; // the stream does not keep it
};

@interface FloofyStreamOutput : NSObject <SCStreamOutput, SCStreamDelegate>
@end

@implementation FloofyStreamOutput {
@public
    void (^onSample)(CMSampleBufferRef);
    void (^onEnd)();
}

- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type
{
    if (type == SCStreamOutputTypeScreen)
        onSample(sample);
}

- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error
{
    onEnd();
}

@end

ScreenCapture::ScreenCapture() = default;

ScreenCapture::~ScreenCapture()
{
    close();
}

ScreenCapture::Result ScreenCapture::open()
{
    m_display = CGMainDisplayID();
    m_pixels = pixelsOf(m_display);
    if (m_display == kCGNullDirectDisplay || m_pixels.isEmpty() || CGDisplayIsAsleep(m_display))
        return Result::NoDisplay;
    // Without this, macOS would ask the user again and again.
    if (!CGPreflightScreenCaptureAccess())
        return Result::Failed;
    const Result failure = LockScreen::isUp() ? Result::Protected : Result::Failed;

    __block SCDisplay *display = nil;
    const CGDirectDisplayID wanted = m_display;
    const bool listed = await(^(dispatch_block_t done) {
        [SCShareableContent getShareableContentExcludingDesktopWindows:NO onScreenWindowsOnly:YES
                                                     completionHandler:^(SCShareableContent *content, NSError *) {
            for (SCDisplay *candidate in content.displays) {
                if (candidate.displayID == wanted)
                    display = candidate;
            }
            done();
        }];
    });
    if (!listed || !display)
        return failure;

    const QSize size = VideoEncoder::sizeFor(m_pixels);
    SCStreamConfiguration *configuration = [[SCStreamConfiguration alloc] init];
    configuration.width = size_t(size.width());
    configuration.height = size_t(size.height());
    configuration.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    configuration.colorMatrix = kCGDisplayStreamYCbCrMatrix_ITU_R_709_2;
    configuration.colorSpaceName = kCGColorSpaceSRGB;
    configuration.minimumFrameInterval = CMTimeMake(1, kFps);
    configuration.queueDepth = kQueue;
    configuration.showsCursor = NO; // the master draws it, so it does not lag behind

    const auto shared = std::make_shared<Stream>();
    FloofyStreamOutput *output = [[FloofyStreamOutput alloc] init];
    // The stream outlives neither: close() waits for its end.
    const std::weak_ptr<Stream> weak = shared;
    output->onSample = ^(CMSampleBufferRef sample) {
        const std::shared_ptr<Stream> stream = weak.lock();
        const CVPixelBufferRef picture = CMSampleBufferGetImageBuffer(sample);
        const CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
        if (!stream || !picture || !attachments || CFArrayGetCount(attachments) == 0)
            return;
        NSDictionary *info = (__bridge NSDictionary *) CFArrayGetValueAtIndex(attachments, 0);
        if ([info[SCStreamFrameInfoStatus] integerValue] != SCFrameStatusComplete)
            return;
        {
            std::lock_guard<std::mutex> lock(stream->mutex);
            stream->picture = CfPtr<CVPixelBufferRef>::shared(picture);
            stream->presentedAt = [info[SCStreamFrameInfoDisplayTime] unsignedLongLongValue];
        }
        stream->wake.notify_one();
    };
    output->onEnd = ^{
        if (const std::shared_ptr<Stream> stream = weak.lock()) {
            {
                std::lock_guard<std::mutex> lock(stream->mutex);
                stream->ended = true;
            }
            stream->wake.notify_one();
        }
    };

    SCContentFilter *filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
    SCStream *stream = [[SCStream alloc] initWithFilter:filter configuration:configuration delegate:output];
    dispatch_queue_t queue = dispatch_queue_create("floofy-capture", dispatch_queue_attr_make_with_qos_class(
        DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    NSError *error = nil;
    if (![stream addStreamOutput:output type:SCStreamOutputTypeScreen sampleHandlerQueue:queue error:&error])
        return failure;
    shared->stream = stream;
    shared->output = output;
    m_stream = shared;
    __block bool started = false;
    const bool answered = await(^(dispatch_block_t done) {
        [stream startCaptureWithCompletionHandler:^(NSError *problem) {
            started = !problem;
            done();
        }];
    });
    if (!answered || !started)
        return failure;

    m_screen = QRect(-Screens::desktop().topLeft(), m_pixels);
    ++m_generation;
    m_sinceOpen.start();
    return Result::Unchanged;
}

void ScreenCapture::close()
{
    if (m_stream) {
        SCStream *stream = m_stream->stream;
        await(^(dispatch_block_t done) {
            [stream stopCaptureWithCompletionHandler:^(NSError *) { done(); }];
        });
    }
    m_stream.reset();
    m_picture.reset();
}

ScreenCapture::Result ScreenCapture::next(int timeoutMs)
{
    @autoreleasepool {
        // Another main display or another mode of it needs another stream.
        if (m_stream && (CGMainDisplayID() != m_display || pixelsOf(m_display) != m_pixels))
            close();
        keepAwake();
        if (!m_stream) {
            const Result opened = open();
            if (opened != Result::Unchanged) {
                close();
                return opened;
            }
        }
        readCursor();

        std::unique_lock<std::mutex> lock(m_stream->mutex);
        m_stream->wake.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return m_stream->ended || m_stream->picture; });
        if (m_stream->ended) {
            // The usual reasons: the display is gone, or the user stopped it. Open again next time.
            lock.unlock();
            close();
            return Result::Unchanged;
        }
        if (!m_stream->picture) {
            lock.unlock();
            // Every stream starts with a picture. One that does not, on the lock screen, never will.
            if (m_picture || m_sinceOpen.elapsed() < kAnswerSeconds * 1000 || !LockScreen::isUp())
                return Result::Unchanged;
            close();
            return Result::Protected;
        }
        m_picture = std::move(m_stream->picture);
        m_presentedAt = m_stream->presentedAt;
        return Result::Picture;
    }
}

// The lock screen switches the display off after a minute without input, even if something asks macOS
// to keep it on. There is nothing to capture then.
void ScreenCapture::keepAwake()
{
    if (m_sinceAwake.isValid() && m_sinceAwake.elapsed() < kAwakeMs)
        return;
    m_sinceAwake.start();
    if (LockScreen::isUp() || CGDisplayIsAsleep(CGMainDisplayID()))
        IOPMAssertionDeclareUserActivity(CFSTR("Floofy shows this screen"), kIOPMUserActiveLocal, &m_activity);
}

// ScreenCaptureKit does not tell the look of the cursor. AppKit does, though Apple would rather have it
// in the picture.
void ScreenCapture::readCursor()
{
    if (m_sinceCursor.isValid() && m_sinceCursor.elapsed() < kCursorMs)
        return;
    m_sinceCursor.start();
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    NSCursor *cursor = NSCursor.currentSystemCursor;
#pragma clang diagnostic pop
    Cursor now;
    now.visible = true;
    if (cursor) {
        const double scale = Displays::state().scale;
        now.image = imageOf(cursor);
        now.hotSpot = QPoint(qRound(cursor.hotSpot.x * scale), qRound(cursor.hotSpot.y * scale));
    }
    if (now.visible == m_cursor.visible && now.hotSpot == m_cursor.hotSpot && now.image == m_cursor.image)
        return;
    m_cursor = now;
    m_cursorChanged = true;
}

bool ScreenCapture::takeCursorChange()
{
    const bool changed = m_cursorChanged;
    m_cursorChanged = false;
    return changed;
}
