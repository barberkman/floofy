#include "platform/ClipboardWatcher.h"

#include <QTimer>

#import <AppKit/AppKit.h>

namespace {
constexpr int kLookMs = 400;
}

// macOS tells nobody about a change, and Qt only looks when Floofy becomes the active program. The
// number of changes can be read without looking at what is there, which macOS may ask the user about.
struct ClipboardWatcher::Private
{
    QTimer timer;
    NSInteger seen = NSPasteboard.generalPasteboard.changeCount;
};

ClipboardWatcher::ClipboardWatcher(QObject *parent)
    : QObject(parent)
    , d(std::make_unique<Private>())
{
    connect(&d->timer, &QTimer::timeout, this, [this] {
        const NSInteger count = NSPasteboard.generalPasteboard.changeCount;
        if (count == d->seen)
            return;
        d->seen = count;
        emit changed();
    });
    d->timer.start(kLookMs);
}

ClipboardWatcher::~ClipboardWatcher() = default;

void ClipboardWatcher::skipOwn()
{
    d->seen = NSPasteboard.generalPasteboard.changeCount;
}
