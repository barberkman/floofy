#include "ClipboardSync.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>

ClipboardSync::ClipboardSync(QObject *parent)
    : QObject(parent)
{
    connect(&m_watcher, &ClipboardWatcher::changed, this, &ClipboardSync::onChanged);
}

void ClipboardSync::apply(const QString &text, const QImage &image)
{
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!image.isNull())
        clipboard->setImage(image);
    else
        clipboard->setText(text);
    m_watcher.skipOwn(); // it came from another PC; sending it back would loop
}

void ClipboardSync::onChanged()
{
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    if (!data)
        return;
    // Text first: spreadsheets and editors offer a picture of the text as well.
    if (data->hasText()) {
        const QString text = data->text();
        if (!text.isEmpty())
            emit textCopied(text);
    } else if (data->hasImage()) {
        const QImage image = qvariant_cast<QImage>(data->imageData());
        if (!image.isNull())
            emit imageCopied(image);
    }
}
