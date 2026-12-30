#include "platform/InstallerRun.h"

#include <QDir>
#include <QWinEventNotifier>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

struct InstallerRun::Running
{
    HANDLE file = INVALID_HANDLE_VALUE; // keeps other programs from changing it, from the check on
    HANDLE process = nullptr;
    std::unique_ptr<QWinEventNotifier> watch;

    ~Running()
    {
        watch.reset();
        if (process)
            CloseHandle(process);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
    }
};

InstallerRun::InstallerRun(QObject *parent)
    : QObject(parent)
{
}

InstallerRun::~InstallerRun() = default;

bool InstallerRun::start(const floofy::Release &release, const QString &path)
{
    m_running.reset();
    auto running = std::make_unique<Running>();
    const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
    // Others may only read it from here on.
    running->file = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (running->file == INVALID_HANDLE_VALUE || !floofy::isInstallerOf(release, path))
        return false;

    // Not "runas": the installer gets its rights itself and can then still open Floofy without them.
    SHELLEXECUTEINFOW info = { sizeof(info) };
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpFile = file.c_str();
    info.lpParameters = L"/SILENT /NORESTART";
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info) || !info.hProcess)
        return false;
    running->process = info.hProcess;
    running->watch = std::make_unique<QWinEventNotifier>(running->process);
    m_running = std::move(running);
    connect(m_running->watch.get(), &QWinEventNotifier::activated, this, [this] {
        m_running->watch->setEnabled(false);
        // Not from inside its own signal.
        QMetaObject::invokeMethod(this, [this] {
            m_running.reset();
            emit ended();
        }, Qt::QueuedConnection);
    });
    return true;
}
