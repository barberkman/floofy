#include "platform/Autostart.h"

#include <QCoreApplication>
#include <QDir>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {

constexpr wchar_t kRun[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// What the user has turned off in Task Manager or Windows' settings; the entry above stays then.
constexpr wchar_t kApproved[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

std::wstring nameOf(const QString &profile)
{
    return (profile.isEmpty() ? QString("Floofy") : "Floofy-" + profile).toStdWString();
}

} // namespace

bool Autostart::isOn(const QString &profile)
{
    const std::wstring name = nameOf(profile);
    if (RegGetValueW(HKEY_CURRENT_USER, kRun, name.c_str(), RRF_RT_REG_SZ, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
        return false;
    BYTE approved[12] = {};
    DWORD size = sizeof(approved);
    const bool known = RegGetValueW(HKEY_CURRENT_USER, kApproved, name.c_str(), RRF_RT_REG_BINARY, nullptr, approved, &size) == ERROR_SUCCESS;
    return !known || (approved[0] & 1) == 0; // odd: turned off
}

bool Autostart::set(const QString &profile, bool on)
{
    const std::wstring name = nameOf(profile);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kApproved, name.c_str());
    if (!on) {
        const LSTATUS status = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, name.c_str());
        return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
    }
    QString command = "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --tray";
    if (!profile.isEmpty())
        command += " --profile \"" + profile + "\"";
    const std::wstring value = command.toStdWString();
    return RegSetKeyValueW(HKEY_CURRENT_USER, kRun, name.c_str(), REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
