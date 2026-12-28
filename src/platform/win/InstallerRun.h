#pragma once

#include "core/Release.h"

#include <QObject>

#include <memory>

class QWinEventNotifier;

// Starts a downloaded installer. It asks for an administrator's approval by itself, closes Floofy
// and opens the new one. So when it has ended and this Floofy is still here, the user said no.
class InstallerRun : public QObject
{
    Q_OBJECT

public:
    explicit InstallerRun(QObject *parent = nullptr);
    ~InstallerRun() override; // it goes on

    // False when the file is not the release's installer, or could not be started.
    bool start(const floofy::Release &release, const QString &path);

signals:
    void ended();

private:
    void close();

    void *m_file = nullptr; // keeps other programs from changing it, from the check on
    void *m_process = nullptr;
    std::unique_ptr<QWinEventNotifier> m_watch;
};
