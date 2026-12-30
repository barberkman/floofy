#pragma once

#include "core/Release.h"

#include <QObject>

#include <memory>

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
    struct Running;
    std::unique_ptr<Running> m_running; // the installer, while it runs
};
