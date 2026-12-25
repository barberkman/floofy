#include "Install.h"

#include "ServiceConfig.h"
#include "platform/win/ServiceNames.h"

#include <QCoreApplication>
#include <QDir>
#include <QProcess>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

namespace {

constexpr DWORD kStopTimeoutMs = 15000;
const QString kFirewallRule = "Floofy service";
// The service, the Qt libraries it uses and the MSVC runtime.
const QStringList kFiles = { QString::fromWCharArray(ServiceNames::kExe), "Qt6Core*.dll", "Qt6Gui*.dll", "Qt6Network*.dll",
                             "msvcp140*.dll", "vcruntime140*.dll" };

// Closes a service manager handle at the end of its scope.
struct ServiceHandle
{
    SC_HANDLE handle;
    ~ServiceHandle() { if (handle) CloseServiceHandle(handle); }
    operator SC_HANDLE() const { return handle; }
};

const wchar_t *wide(const QString &text)
{
    return reinterpret_cast<const wchar_t *>(text.utf16());
}

QString installFolder()
{
    PWSTR path = nullptr;
    QString folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &path)))
        folder = QString::fromWCharArray(path) + "\\" + QString::fromWCharArray(ServiceNames::kFolder);
    CoTaskMemFree(path);
    return folder;
}

// Waits until the service has ended, so its files can be replaced.
DWORD stop(SC_HANDLE service)
{
    SERVICE_STATUS status = {};
    if (!ControlService(service, SERVICE_CONTROL_STOP, &status)) {
        const DWORD error = GetLastError();
        if (error != ERROR_SERVICE_NOT_ACTIVE)
            return error;
        return ERROR_SUCCESS;
    }
    for (DWORD waited = 0; waited < kStopTimeoutMs; waited += 100) {
        if (!QueryServiceStatus(service, &status))
            return GetLastError();
        if (status.dwCurrentState == SERVICE_STOPPED)
            return ERROR_SUCCESS;
        Sleep(100);
    }
    return ERROR_SERVICE_REQUEST_TIMEOUT;
}

// A file that a process which is just ending still holds is tried again for a moment.
DWORD copyFiles(const QString &folder)
{
    const QDir source(QCoreApplication::applicationDirPath());
    if (QDir(folder) == source)
        return ERROR_SUCCESS;
    if (!CreateDirectoryW(wide(folder), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return GetLastError();
    const QStringList files = source.entryList(kFiles, QDir::Files);
    for (const QString &file : files) {
        const QString from = QDir::toNativeSeparators(source.filePath(file));
        const QString to = folder + "\\" + file;
        DWORD error = ERROR_SUCCESS;
        for (int attempt = 0; attempt < 20; ++attempt) {
            error = CopyFileW(wide(from), wide(to), FALSE) ? ERROR_SUCCESS : GetLastError();
            if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED && error != ERROR_USER_MAPPED_FILE)
                break;
            Sleep(100);
        }
        if (error != ERROR_SUCCESS)
            return error;
    }
    return ERROR_SUCCESS;
}

bool netsh(const QStringList &arguments)
{
    wchar_t system[MAX_PATH] = {};
    GetSystemDirectoryW(system, MAX_PATH); // not whatever netsh the search path finds first
    return QProcess::execute(QString::fromWCharArray(system) + "\\netsh.exe",
                             QStringList{ "advfirewall", "firewall" } + arguments) == 0;
}

} // namespace

int Install::install(const QString &settingsPath)
{
    const std::optional<ServiceConfig> config = settingsPath.isEmpty() ? ServiceConfig::load()
                                                                       : ServiceConfig::fromSettings(settingsPath);
    if (!config)
        return ERROR_INVALID_DATA;
    const QString folder = installFolder();
    if (folder.isEmpty())
        return ERROR_PATH_NOT_FOUND;
    const QString exe = folder + "\\" + QString::fromWCharArray(ServiceNames::kExe);
    const QString command = "\"" + exe + "\" --service";

    const ServiceHandle manager{ OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE) };
    if (!manager)
        return ERROR_ACCESS_DENIED; // GetLastError() is not reliable here on every PC
    ServiceHandle service{ OpenServiceW(manager, ServiceNames::kService, SERVICE_ALL_ACCESS) };
    if (service) {
        if (const DWORD error = stop(service))
            return int(error);
    }
    if (const DWORD error = copyFiles(folder))
        return int(error);
    if (!service) {
        service.handle = CreateServiceW(manager, ServiceNames::kService, ServiceNames::kDisplayName, SERVICE_ALL_ACCESS,
                                        SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, wide(command),
                                        nullptr, nullptr, nullptr, nullptr, nullptr);
        if (!service)
            return int(GetLastError());
    }

    wchar_t description[] = L"Lets the master PC control programs that run as administrator, UAC prompts and the lock screen.";
    SERVICE_DESCRIPTIONW text = { description };
    ChangeServiceConfig2W(service, SERVICE_CONFIG_DESCRIPTION, &text);
    SC_ACTION restart = { SC_ACTION_RESTART, 1000 };
    SERVICE_FAILURE_ACTIONSW failure = {};
    failure.dwResetPeriod = 60;
    failure.cActions = 1;
    failure.lpsaActions = &restart;
    ChangeServiceConfig2W(service, SERVICE_CONFIG_FAILURE_ACTIONS, &failure);

    if (const DWORD error = config->save())
        return int(error);
    // Without the rule Windows would have to ask, and it cannot ask on behalf of a service.
    netsh({ "delete", "rule", "name=" + kFirewallRule });
    if (!netsh({ "add", "rule", "name=" + kFirewallRule, "dir=in", "action=allow", "program=" + exe, "enable=yes" }))
        return ERROR_SERVICE_SPECIFIC_ERROR;
    return StartServiceW(service, 0, nullptr) ? 0 : int(GetLastError());
}

int Install::uninstall()
{
    const ServiceHandle manager{ OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT) };
    if (!manager)
        return ERROR_ACCESS_DENIED; // GetLastError() is not reliable here on every PC
    {
        const ServiceHandle service{ OpenServiceW(manager, ServiceNames::kService, SERVICE_ALL_ACCESS) };
        if (service) {
            if (const DWORD error = stop(service))
                return int(error);
            ServiceConfig::remove();
            if (!DeleteService(service))
                return int(GetLastError());
        } else if (GetLastError() != ERROR_SERVICE_DOES_NOT_EXIST) {
            return int(GetLastError());
        }
    }
    netsh({ "delete", "rule", "name=" + kFirewallRule });
    // Only what install() put there.
    const QString folder = installFolder();
    if (!folder.isEmpty() && QDir(folder) != QDir(QCoreApplication::applicationDirPath())) {
        const QStringList files = QDir(folder).entryList(kFiles, QDir::Files);
        for (const QString &file : files)
            QFile::remove(folder + "/" + file);
        RemoveDirectoryW(wide(folder)); // stays when something else is in it
    }
    return 0;
}
