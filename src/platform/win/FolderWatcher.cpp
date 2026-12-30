#include "platform/FolderWatcher.h"

#include <QDir>
#include <QWinEventNotifier>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {
constexpr int kDelayMs = 2000;
}

struct FolderWatcher::Handles
{
    HANDLE directory = INVALID_HANDLE_VALUE;
    OVERLAPPED overlapped{};
    QWinEventNotifier *notifier = nullptr;
    // What changed is not looked at; Windows still needs somewhere to write it.
    alignas(DWORD) char buffer[16 * 1024];
};

FolderWatcher::FolderWatcher(const QString &folder, QObject *parent)
    : QObject(parent)
    , m_folder(folder)
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(kDelayMs);
    connect(&m_delay, &QTimer::timeout, this, &FolderWatcher::changed);

    const QString native = QDir::toNativeSeparators(folder);
    const HANDLE directory = CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()), FILE_LIST_DIRECTORY,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (directory == INVALID_HANDLE_VALUE)
        return;
    m_handles = std::make_unique<Handles>();
    m_handles->directory = directory;
    m_handles->overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_handles->notifier = new QWinEventNotifier(m_handles->overlapped.hEvent, this);
    connect(m_handles->notifier, &QWinEventNotifier::activated, this, &FolderWatcher::onEvent);
    if (!listen())
        m_handles->notifier->setEnabled(false);
}

FolderWatcher::~FolderWatcher()
{
    if (!m_handles)
        return;
    delete m_handles->notifier;
    // Windows may still write to the buffer until the cancelled read has come back.
    if (CancelIoEx(m_handles->directory, &m_handles->overlapped)) {
        DWORD bytes = 0;
        GetOverlappedResult(m_handles->directory, &m_handles->overlapped, &bytes, TRUE);
    }
    CloseHandle(m_handles->directory);
    CloseHandle(m_handles->overlapped.hEvent);
}

// Asks Windows for the next change anywhere below the folder. The answer signals the event.
bool FolderWatcher::listen()
{
    return ReadDirectoryChangesW(m_handles->directory, m_handles->buffer, sizeof(m_handles->buffer), TRUE,
                                 FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME
                                     | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE,
                                 nullptr, &m_handles->overlapped, nullptr);
}

void FolderWatcher::onEvent()
{
    if (!m_delay.isActive())
        m_delay.start();
    // Listening again also resets the event. It fails once the folder is gone; the event
    // would then stay signalled, so the notifier is switched off.
    if (!listen())
        m_handles->notifier->setEnabled(false);
}
