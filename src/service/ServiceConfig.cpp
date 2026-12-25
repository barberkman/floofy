#include "ServiceConfig.h"

#include "platform/win/ServiceNames.h"

#include <QSettings>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>

namespace {
const std::wstring kPath = std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\") + ServiceNames::kService + L"\\Parameters";
}

std::optional<ServiceConfig> ServiceConfig::load()
{
    ServiceConfig config;
    DWORD port = 0;
    DWORD size = sizeof(port);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kPath.c_str(), L"Port", RRF_RT_REG_DWORD, nullptr, &port, &size) != ERROR_SUCCESS)
        return std::nullopt;
    size = DWORD(config.key.size());
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kPath.c_str(), L"Key", RRF_RT_REG_BINARY, nullptr, config.key.data(), &size) != ERROR_SUCCESS
        || size != config.key.size())
        return std::nullopt;
    config.port = quint16(port);
    return config;
}

std::optional<ServiceConfig> ServiceConfig::fromSettings(const QString &path)
{
    const QSettings settings(path, QSettings::IniFormat);
    const QString passphrase = settings.value("slaveKey").toString();
    const int port = settings.value("listenPort", floofy::kDefaultPort).toInt();
    if (passphrase.isEmpty() || port < 1 || port > 65535 - floofy::kBulkPortOffset)
        return std::nullopt;
    return ServiceConfig{ quint16(port), floofy::deriveKey(passphrase) };
}

void ServiceConfig::remove()
{
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, kPath.c_str());
}

unsigned long ServiceConfig::save() const
{
    // SYSTEM and administrators only, and nothing inherited: by default every user may read
    // what is stored below a service.
    SECURITY_ATTRIBUTES security = { sizeof(security) };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;KA;;;SY)(A;OICI;KA;;;BA)", SDDL_REVISION_1,
                                                              &security.lpSecurityDescriptor, nullptr))
        return GetLastError();
    // The security only applies to a key that is created here, so an old one goes first.
    remove();
    HKEY handle = nullptr;
    DWORD disposition = 0;
    LSTATUS status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kPath.c_str(), 0, nullptr, 0, KEY_SET_VALUE, &security, &handle, &disposition);
    LocalFree(security.lpSecurityDescriptor);
    if (status != ERROR_SUCCESS)
        return DWORD(status);
    if (disposition != REG_CREATED_NEW_KEY) {
        RegCloseKey(handle);
        return ERROR_ALREADY_EXISTS;
    }
    const DWORD portValue = port;
    status = RegSetValueExW(handle, L"Port", 0, REG_DWORD, reinterpret_cast<const BYTE *>(&portValue), sizeof(portValue));
    if (status == ERROR_SUCCESS)
        status = RegSetValueExW(handle, L"Key", 0, REG_BINARY, key.data(), DWORD(key.size()));
    RegCloseKey(handle);
    return DWORD(status);
}
