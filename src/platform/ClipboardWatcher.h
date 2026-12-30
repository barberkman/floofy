#pragma once

#include <QObject>

#include <memory>

// Tells when another program has put something on the clipboard. GUI thread only.
class ClipboardWatcher : public QObject
{
    Q_OBJECT

public:
    explicit ClipboardWatcher(QObject *parent = nullptr);
    ~ClipboardWatcher() override;

    // To be called right after Floofy itself has put something there, which is no news.
    void skipOwn();

signals:
    void changed();

private:
    struct Private;
    std::unique_ptr<Private> d;
};
