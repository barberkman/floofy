#include "InstallerRun.h"

#include <QDir>
#include <QWinEventNotifier>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

InstallerRun::InstallerRun(QObject *parent)
    : QObject(parent)
{
}

InstallerRun::~InstallerRun()
{
    close();
}

bool InstallerRun::start(const floofy::Release &release, const QString &path)
{
    close();
    const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
    // Others may only read it from here on.
    m_file = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (m_file == INVALID_HANDLE_VALUE) {
        m_file = nullptr;
        return false;
    }
    if (!floofy::isInstallerOf(release, path)) {
        close();
        return false;
    }

    // Not "runas": the installer gets its rights itself and can then still open Floofy without them.
    SHELLEXECUTEINFOW info = { sizeof(info) };
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpFile = file.c_str();
    info.lpParameters = L"/SILENT /NORESTART";
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info) || !info.hProcess) {
        close();
        return false;
    }
    m_process = info.hProcess;
    m_watch = std::make_unique<QWinEventNotifier>(m_process);
    connect(m_watch.get(), &QWinEventNotifier::activated, this, [this] {
        m_watch->setEnabled(false);
        // Not from inside its own signal.
        QMetaObject::invokeMethod(this, [this] {
            close();
            emit ended();
        }, Qt::QueuedConnection);
    });
    return true;
}

void InstallerRun::close()
{
    m_watch.reset();
    if (m_process)
        CloseHandle(m_process);
    if (m_file)
        CloseHandle(m_file);
    m_process = m_file = nullptr;
}
