#include "platform/ClipboardWatcher.h"

#include <QClipboard>
#include <QGuiApplication>

struct ClipboardWatcher::Private
{
};

ClipboardWatcher::ClipboardWatcher(QObject *parent)
    : QObject(parent)
{
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
        if (!QGuiApplication::clipboard()->ownsClipboard())
            emit changed();
    });
}

ClipboardWatcher::~ClipboardWatcher() = default;

// Windows tells whose it is.
void ClipboardWatcher::skipOwn()
{
}
