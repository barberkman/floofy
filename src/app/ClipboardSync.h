#pragma once

#include "platform/ClipboardWatcher.h"

#include <QImage>
#include <QObject>
#include <QString>

// Watches this PC's clipboard and applies the other PCs' clipboards to it. GUI thread only:
// the system clipboard belongs to it.
class ClipboardSync : public QObject
{
    Q_OBJECT

public:
    explicit ClipboardSync(QObject *parent = nullptr);

    // Another PC's clipboard arrived: a picture if image is set, otherwise text.
    void apply(const QString &text, const QImage &image);

signals:
    // Something was copied on this PC.
    void textCopied(const QString &text);
    void imageCopied(const QImage &image);

private:
    void onChanged();

    ClipboardWatcher m_watcher;
};
