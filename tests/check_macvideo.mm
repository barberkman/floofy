// Manual check, not part of ctest because it measures: how long do encoding and decoding take on this
// Mac, is the picture still the same afterwards, and what comes from its screen?
//
//   cmake --build --preset mac-release --target check_macvideo
//   build/Release/check_macvideo
// The part about the screen needs the permission "Screen Recording" for the program it is started from.

#include "core/Clock.h"
#include "platform/mac/ScreenCapture.h"
#include "platform/mac/StreamerSupport.h"
#include "platform/mac/VideoDecoder.h"
#include "platform/mac/VideoEncoder.h"

#include <QGuiApplication>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

using floofy::nowUs;

namespace {

int s_failures = 0;

void report(bool ok, const QString &what)
{
    s_failures += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", qPrintable(what));
    std::fflush(stdout);
}

QString summary(std::vector<double> values)
{
    if (values.empty())
        return "none";
    std::sort(values.begin(), values.end());
    return QString("%1 ms, at worst %2").arg(values[values.size() / 2], 0, 'f', 1).arg(values.back(), 0, 'f', 1);
}

// Something that changes everywhere with every picture. Y is the brightness, in the video's range.
CfPtr<CVPixelBufferRef> draw(const QSize &size, int frame)
{
    CfPtr<CVPixelBufferRef> picture;
    CVPixelBufferCreate(nullptr, size_t(size.width()), size_t(size.height()), kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                        (__bridge CFDictionaryRef) @{ (__bridge NSString *) kCVPixelBufferIOSurfacePropertiesKey: @{} }, picture.out());
    CVPixelBufferLockBaseAddress(picture.get(), 0);
    for (size_t plane = 0; plane < 2; ++plane) {
        auto *base = static_cast<uchar *>(CVPixelBufferGetBaseAddressOfPlane(picture.get(), plane));
        const size_t stride = CVPixelBufferGetBytesPerRowOfPlane(picture.get(), plane);
        for (size_t y = 0; y < CVPixelBufferGetHeightOfPlane(picture.get(), plane); ++y) {
            for (size_t x = 0; x < size_t(size.width()); ++x)
                base[y * stride + x] = plane == 0 ? uchar(16 + ((x / 8 + y / 8 + size_t(frame)) * 7) % 220) : 128;
        }
    }
    CVPixelBufferUnlockBaseAddress(picture.get(), 0);
    return picture;
}

// How far the decoded picture is from the one that was drawn, on average, out of 255.
double difference(CVPixelBufferRef drawn, CVPixelBufferRef decoded)
{
    CVPixelBufferLockBaseAddress(drawn, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferLockBaseAddress(decoded, kCVPixelBufferLock_ReadOnly);
    const auto *y = static_cast<const uchar *>(CVPixelBufferGetBaseAddressOfPlane(drawn, 0));
    const auto *bgra = static_cast<const uchar *>(CVPixelBufferGetBaseAddress(decoded));
    double sum = 0;
    int count = 0;
    for (size_t row = 4; row < CVPixelBufferGetHeight(drawn); row += 8) { // the middles of the squares
        for (size_t x = 4; x < CVPixelBufferGetWidth(drawn); x += 8, ++count) {
            const double grey = (y[row * CVPixelBufferGetBytesPerRowOfPlane(drawn, 0) + x] - 16) * 255.0 / 219;
            sum += std::abs(grey - bgra[row * CVPixelBufferGetBytesPerRow(decoded) + x * 4 + 1]);
        }
    }
    CVPixelBufferUnlockBaseAddress(decoded, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferUnlockBaseAddress(drawn, kCVPixelBufferLock_ReadOnly);
    return sum / count;
}

void measure(const QSize &size, bool hardware)
{
    VideoEncoder encoder;
    VideoDecoder decoder;
    if (!encoder.open(size, hardware))
        return report(false, QString("an encoder for %1x%2").arg(size.width()).arg(size.height()));
    std::vector<double> encoding, decoding;
    qint64 bytes = 0;
    bool good = true;
    int keys = 0;
    CfPtr<CVPixelBufferRef> last;
    constexpr int kFrames = 90;
    for (int i = 0; i < kFrames && good; ++i) {
        last = draw(size, i);
        QList<VideoEncoder::Frame> frames;
        quint64 start = nowUs();
        good = encoder.encode(last.get(), i == 0 || i == 60, frames) && frames.size() == 1;
        encoding.push_back(double(nowUs() - start) / 1000);
        if (!good)
            break;
        keys += frames[0].key;
        bytes += frames[0].data.size();
        int pictures = 0;
        start = nowUs();
        good = decoder.decode(frames[0].data, pictures) && pictures == 1;
        decoding.push_back(double(nowUs() - start) / 1000);
    }
    report(good && keys == 2, QString("%1x%2 %3: every picture comes back at once, key frames only when asked for (%4)")
                                  .arg(size.width()).arg(size.height()).arg(encoder.isHardware() ? "in hardware" : "on the processor").arg(keys));
    std::printf("      encoding %s; decoding %s; %.0f Mbit/s\n", qPrintable(summary(encoding)), qPrintable(summary(decoding)),
                double(bytes) * 8 * 60 / kFrames / 1e6);
    if (good) {
        const double off = difference(last.get(), decoder.picture().get());
        report(off < 6, QString("  the picture is the same, off by %1 of 255").arg(off, 0, 'f', 1));
    }
}

void measureScreen()
{
    const StreamingThread thread;
    ScreenCapture capture;
    VideoEncoder encoder;
    std::vector<double> age;
    int pictures = 0;
    ScreenCapture::Result result = ScreenCapture::Result::Unchanged;
    const quint64 start = nowUs();
    while (nowUs() - start < 5 * 1000 * 1000) {
        result = capture.next(100);
        if (result != ScreenCapture::Result::Picture) {
            if (result != ScreenCapture::Result::Unchanged)
                break;
            continue;
        }
        QList<VideoEncoder::Frame> frames;
        if ((!encoder.isOpen() && !openEncoder(encoder, capture, true)) || !encoder.encode(capture.picture(), pictures == 0, frames)) {
            report(false, "the screen is encoded");
            return;
        }
        ++pictures;
        age.push_back(pictureAgeUs(capture) / 1000.0);
    }
    if (result == ScreenCapture::Result::Failed && !CGPreflightScreenCaptureAccess()) {
        std::printf("      NOT CHECKED: the screen, as this program is not allowed to record it\n");
        return;
    }
    report(pictures > 0, QString("the screen, %1x%2: %3 pictures in 5 s").arg(capture.screen().width()).arg(capture.screen().height()).arg(pictures));
    std::printf("      from the screen to an encoded picture: %s\n", qPrintable(summary(age)));
    report(!capture.cursor().image.isNull(), QString("the cursor, %1x%2").arg(capture.cursor().image.width()).arg(capture.cursor().image.height()));
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    std::thread([] {
        @autoreleasepool {
            measure(QSize(1920, 1080), true);
            measure(QSize(2560, 1440), true);
            measure(QSize(4096, 2304), true);
            measure(QSize(1458, 1062), true); // no multiple of 16
            measure(QSize(1920, 1080), false);
            measureScreen();
        }
        QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    }).detach();
    app.exec();
    std::printf(s_failures ? "\n%d of the checks failed\n" : "\nall is well\n", s_failures);
    return s_failures ? 1 : 0;
}
