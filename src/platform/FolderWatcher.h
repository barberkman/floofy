#pragma once

#include <QObject>
#include <QTimer>

#include <memory>

// Tells when anything below a folder changes, however deep: a file written, added, renamed or
// removed. A folder that is missing when the watcher is made is not watched.
class FolderWatcher : public QObject
{
    Q_OBJECT

public:
    explicit FolderWatcher(const QString &folder, QObject *parent = nullptr);
    ~FolderWatcher() override;

    QString folder() const { return m_folder; }

signals:
    // Emitted two seconds after the first change, so one signal covers a burst of them. The
    // wait is not extended by later changes: a folder that is written to all the time still
    // reports every two seconds.
    void changed();

private:
    struct Handles;

    bool listen();
    void onEvent();

    const QString m_folder;
    std::unique_ptr<Handles> m_handles; // empty when the folder is not watched
    QTimer m_delay;
};
