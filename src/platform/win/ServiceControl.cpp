#include "platform/ServiceControl.h"

#include "ServiceNames.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

namespace {

constexpr int kRetryMs = 1000;

QString ownExe()
{
    return QCoreApplication::applicationDirPath() + "/" + QString::fromWCharArray(ServiceNames::kExe);
}

// What the service manager starts, or nothing when the service is not installed.
QString installedExe()
{
    QString path;
    const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    const SC_HANDLE service = manager ? OpenServiceW(manager, ServiceNames::kService, SERVICE_QUERY_CONFIG) : nullptr;
    if (service) {
        alignas(QUERY_SERVICE_CONFIGW) BYTE buffer[8192]; // the most the function ever needs
        DWORD needed = 0;
        const auto config = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(buffer);
        if (QueryServiceConfigW(service, config, sizeof(buffer), &needed))
            path = QString::fromWCharArray(config->lpBinaryPathName).section('"', 1, 1); // "path" --service
        CloseServiceHandle(service);
    }
    if (manager)
        CloseServiceHandle(manager);
    return path;
}

// Runs FloofyService.exe as administrator and waits for it. A Windows error code, 0 for success.
DWORD runElevated(const QString &arguments)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); // ShellExecuteEx may need it
    const std::wstring exe = QDir::toNativeSeparators(ownExe()).toStdWString();
    const std::wstring parameters = arguments.toStdWString();
    SHELLEXECUTEINFOW info = { sizeof(info) };
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = parameters.c_str();
    info.nShow = SW_HIDE;
    const DWORD error = ShellExecuteExW(&info) ? ERROR_SUCCESS : GetLastError(); // ERROR_CANCELLED when the user says no
    CoUninitialize();
    if (error != ERROR_SUCCESS)
        return error;
    if (!info.hProcess)
        return ERROR_SUCCESS;
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = ERROR_SUCCESS;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return code;
}

} // namespace

ServiceControl::ServiceControl(QObject *parent)
    : QObject(parent)
    , m_socket(this)
    , m_retry(this)
{
    m_pool.setMaxThreadCount(1);
    m_retry.setInterval(kRetryMs);
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, [this] { m_socket.connectToServer(ServiceNames::kSocket); });
    connect(&m_socket, &QLocalSocket::connected, this, &ServiceControl::sendCommand);
    connect(&m_socket, &QLocalSocket::readyRead, this, [this] {
        while (m_socket.canReadLine()) {
            const QJsonObject status = QJsonDocument::fromJson(m_socket.readLine()).object();
            emit statusChanged(true, status["listening"].toBool(), status["error"].toString(), status["master"].toString(),
                               status["viewing"].toBool());
        }
    });
    // Not there yet, or gone: it starts with Windows and restarts after an update.
    connect(&m_socket, &QLocalSocket::stateChanged, this, [this](QLocalSocket::LocalSocketState state) {
        if (state != QLocalSocket::UnconnectedState || !m_following)
            return;
        emit statusChanged(false, false, QString(), QString(), false);
        m_retry.start();
    });
}

ServiceControl::~ServiceControl()
{
    leave();
    m_pool.waitForDone();
}

bool ServiceControl::outdated()
{
    const QString path = installedExe();
    if (path.isEmpty())
        return false;
    QFile installed(path);
    QFile own(ownExe());
    if (!installed.open(QIODevice::ReadOnly) || !own.open(QIODevice::ReadOnly))
        return false;
    return installed.size() != own.size() || installed.readAll() != own.readAll();
}

void ServiceControl::install(const QString &settingsPath)
{
    run(settingsPath.isEmpty() ? QString("--install")
                               : QString("--install \"%1\"").arg(QDir::toNativeSeparators(settingsPath)));
}

void ServiceControl::uninstall()
{
    run("--uninstall");
}

void ServiceControl::installDisplay()
{
    run("--install-display");
}

void ServiceControl::uninstallDisplay()
{
    run("--uninstall-display");
}

void ServiceControl::run(const QString &arguments)
{
    m_pool.start([this, arguments] {
        const DWORD error = runElevated(arguments);
        QMetaObject::invokeMethod(this, [this, error] {
            emit finished(error == ERROR_SUCCESS, error == ERROR_SUCCESS ? QString() : qt_error_string(int(error)));
        });
    });
}

void ServiceControl::follow(bool listen)
{
    m_listen = listen;
    if (m_following)
        return sendCommand();
    m_following = true;
    m_socket.connectToServer(ServiceNames::kSocket);
}

void ServiceControl::leave()
{
    if (!m_following)
        return;
    m_following = false;
    m_listen = false;
    m_retry.stop();
    sendCommand();
    m_socket.waitForBytesWritten(500);
    m_socket.abort();
}

void ServiceControl::sendCommand()
{
    if (m_socket.state() == QLocalSocket::ConnectedState)
        m_socket.write(QByteArray(m_listen ? ServiceNames::kResume : ServiceNames::kPause) + '\n');
}
