#include "platform/FolderWatcher.h"

#include "CfPtr.h"

#include <CoreServices/CoreServices.h>

#include <QFileInfo>

namespace {
constexpr int kDelayMs = 2000;
constexpr double kLatency = 0.1; // seconds; macOS collects changes for that long
}

struct FolderWatcher::Handles
{
    FSEventStreamRef stream = nullptr;

    ~Handles()
    {
        FSEventStreamStop(stream);
        FSEventStreamInvalidate(stream);
        FSEventStreamRelease(stream);
    }

    static void onEvents(ConstFSEventStreamRef, void *watcher, size_t, void *, const FSEventStreamEventFlags *, const FSEventStreamEventId *)
    {
        static_cast<FolderWatcher *>(watcher)->onEvent();
    }
};

FolderWatcher::FolderWatcher(const QString &folder, QObject *parent)
    : QObject(parent)
    , m_folder(folder)
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(kDelayMs);
    connect(&m_delay, &QTimer::timeout, this, &FolderWatcher::changed);

    // macOS reports what happens below the real folder, not below a link to it.
    const QString path = QFileInfo(folder).canonicalFilePath();
    if (path.isEmpty())
        return;
    const CfPtr<CFStringRef> name(path.toCFString());
    const void *names[] = { name.get() };
    const CfPtr<CFArrayRef> paths(CFArrayCreate(nullptr, names, 1, &kCFTypeArrayCallBacks));
    FSEventStreamContext context = { 0, this, nullptr, nullptr, nullptr };
    FSEventStreamRef stream = FSEventStreamCreate(nullptr, Handles::onEvents, &context, paths.get(),
                                                  kFSEventStreamEventIdSinceNow, kLatency, kFSEventStreamCreateFlagNoDefer);
    if (!stream)
        return;
    m_handles = std::make_unique<Handles>();
    m_handles->stream = stream;
    FSEventStreamSetDispatchQueue(stream, dispatch_get_main_queue()); // the thread of this object
    FSEventStreamStart(stream);
}

FolderWatcher::~FolderWatcher() = default;

void FolderWatcher::onEvent()
{
    if (!m_delay.isActive())
        m_delay.start();
}
