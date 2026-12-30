#include "DisplayInstall.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cfgmgr32.h>
#include <newdev.h>
#include <setupapi.h>
#include <wincrypt.h>

#include "../../windows/driver/FloofyDisplay.h"

#include <iterator>
#include <string>
#include <vector>

namespace {

// The files are next to Floofy, but the uninstaller must know the certificate without them: the
// service, which has no copy of them, may be all that is left.
const wchar_t *const kStores[] = { L"Root", L"TrustedPublisher" };
constexpr wchar_t kSigner[] = L"Floofy virtual display (one-time key)";

QString file(const QString &name)
{
    return QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/display/" + name);
}

const wchar_t *wide(const QString &text)
{
    return reinterpret_cast<const wchar_t *>(text.utf16());
}

DWORD lastError()
{
    const DWORD error = GetLastError();
    return error != ERROR_SUCCESS ? error : DWORD(ERROR_GEN_FAILURE);
}

struct Store
{
    HCERTSTORE handle;
    explicit Store(const wchar_t *name)
        : handle(CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_LOCAL_MACHINE, name))
    {
    }
    ~Store() { if (handle) CertCloseStore(handle, 0); }
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
};

DWORD trust(const QByteArray &certificate)
{
    for (const wchar_t *name : kStores) {
        const Store store(name);
        if (!store.handle
            || !CertAddEncodedCertificateToStore(store.handle, X509_ASN_ENCODING, reinterpret_cast<const BYTE *>(certificate.constData()),
                                                 DWORD(certificate.size()), CERT_STORE_ADD_REPLACE_EXISTING, nullptr))
            return lastError();
    }
    return ERROR_SUCCESS;
}

// Every build of the driver has a certificate of its own, so this tells whether it is that one.
bool isTrusted(const QByteArray &certificate)
{
    const Store store(kStores[1]);
    const PCCERT_CONTEXT wanted = CertCreateCertificateContext(X509_ASN_ENCODING, reinterpret_cast<const BYTE *>(certificate.constData()),
                                                               DWORD(certificate.size()));
    const PCCERT_CONTEXT found = store.handle && wanted
        ? CertFindCertificateInStore(store.handle, X509_ASN_ENCODING, 0, CERT_FIND_EXISTING, wanted, nullptr) : nullptr;
    if (wanted)
        CertFreeCertificateContext(wanted);
    if (found)
        CertFreeCertificateContext(found);
    return found != nullptr;
}

// Every one of them: an older Floofy's driver had another certificate.
DWORD distrust()
{
    DWORD error = ERROR_SUCCESS;
    for (const wchar_t *name : kStores) {
        const Store store(name);
        if (!store.handle) {
            error = lastError();
            continue;
        }
        while (PCCERT_CONTEXT found = CertFindCertificateInStore(store.handle, X509_ASN_ENCODING, 0, CERT_FIND_SUBJECT_STR_W, kSigner, nullptr)) {
            if (!CertDeleteCertificateFromStore(found)) { // frees it, too
                error = lastError();
                break;
            }
        }
    }
    return error;
}

// The devices with the driver's hardware id: one, or none.
class Devices
{
public:
    Devices()
        : m_list(SetupDiGetClassDevsW(&FloofyDisplay::kClass, nullptr, nullptr, 0))
    {
    }
    ~Devices() { if (m_list != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(m_list); }
    Devices(const Devices &) = delete;
    Devices &operator=(const Devices &) = delete;

    // Stops at the first error. `function` takes the list and a device and returns an error code.
    template <class Function> DWORD forEach(Function function) const
    {
        if (m_list == INVALID_HANDLE_VALUE)
            return lastError();
        SP_DEVINFO_DATA device = {};
        device.cbSize = sizeof(device);
        for (DWORD i = 0; SetupDiEnumDeviceInfo(m_list, i, &device); ++i) {
            wchar_t ids[512] = {};
            if (!SetupDiGetDeviceRegistryPropertyW(m_list, &device, SPDRP_HARDWAREID, nullptr, reinterpret_cast<BYTE *>(ids),
                                                   sizeof(ids) - 2 * sizeof(wchar_t), nullptr))
                continue;
            if (_wcsicmp(ids, FloofyDisplay::kHardwareId) != 0)
                continue;
            if (const DWORD error = function(m_list, device))
                return error;
        }
        return ERROR_SUCCESS;
    }

private:
    HDEVINFO m_list;
};

// The name Windows gave the driver's INF, "oem12.inf", as its device tells it.
std::wstring infOf(HDEVINFO list, SP_DEVINFO_DATA &device)
{
    const HKEY key = SetupDiOpenDevRegKey(list, &device, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_READ);
    if (key == INVALID_HANDLE_VALUE)
        return {};
    wchar_t path[MAX_PATH] = {};
    DWORD size = sizeof(path) - sizeof(wchar_t);
    const LSTATUS status = RegQueryValueExW(key, L"InfPath", nullptr, nullptr, reinterpret_cast<BYTE *>(path), &size);
    RegCloseKey(key);
    return status == ERROR_SUCCESS ? path : L"";
}

DWORD addDevice()
{
    bool there = false;
    if (const DWORD error = Devices().forEach([&there](HDEVINFO, SP_DEVINFO_DATA &) { there = true; return DWORD(ERROR_SUCCESS); }))
        return error;
    if (there)
        return ERROR_SUCCESS;

    const HDEVINFO list = SetupDiCreateDeviceInfoList(&FloofyDisplay::kClass, nullptr);
    if (list == INVALID_HANDLE_VALUE)
        return lastError();
    std::vector<wchar_t> ids(std::begin(FloofyDisplay::kHardwareId), std::end(FloofyDisplay::kHardwareId));
    ids.push_back(0); // a list ends with an empty entry
    SP_DEVINFO_DATA device = {};
    device.cbSize = sizeof(device);
    const bool ok = SetupDiCreateDeviceInfoW(list, L"FloofyDisplay", &FloofyDisplay::kClass, nullptr, nullptr, DICD_GENERATE_ID, &device)
        && SetupDiSetDeviceRegistryPropertyW(list, &device, SPDRP_HARDWAREID, reinterpret_cast<const BYTE *>(ids.data()),
                                             DWORD(ids.size() * sizeof(wchar_t)))
        && SetupDiCallClassInstaller(DIF_REGISTERDEVICE, list, &device);
    const DWORD error = ok ? DWORD(ERROR_SUCCESS) : lastError();
    SetupDiDestroyDeviceInfoList(list);
    return error;
}

// Windows wants to restart to finish that. It works without as far as we are concerned.
DWORD withoutRestart(DWORD error)
{
    return error == ERROR_SUCCESS_REBOOT_REQUIRED ? DWORD(ERROR_SUCCESS) : error;
}

DWORD removeDriver()
{
    std::vector<std::wstring> infs;
    const DWORD error = Devices().forEach([&infs](HDEVINFO list, SP_DEVINFO_DATA &device) {
        const std::wstring inf = infOf(list, device);
        BOOL restart = FALSE;
        if (!DiUninstallDevice(nullptr, list, &device, 0, &restart))
            return lastError();
        if (!inf.empty())
            infs.push_back(inf);
        return DWORD(ERROR_SUCCESS);
    });
    if (error != ERROR_SUCCESS)
        return withoutRestart(error);
    for (const std::wstring &inf : infs) {
        if (!SetupUninstallOEMInfW(inf.c_str(), SUOI_FORCEDELETE, nullptr))
            return withoutRestart(lastError());
    }
    return ERROR_SUCCESS;
}

} // namespace

int DisplayInstall::install()
{
    QFile certificate(file("FloofyDisplay.cer"));
    const QString inf = file("FloofyDisplay.inf");
    if (!certificate.open(QIODevice::ReadOnly) || !QFile::exists(inf))
        return ERROR_FILE_NOT_FOUND;

    // The one before goes first, with its certificate.
    if (const DWORD error = removeDriver())
        return int(error);
    distrust();
    DWORD error = trust(certificate.readAll());
    if (error == ERROR_SUCCESS)
        error = addDevice();
    if (error == ERROR_SUCCESS) {
        BOOL restart = FALSE;
        if (!UpdateDriverForPlugAndPlayDevicesW(nullptr, FloofyDisplay::kHardwareId, wide(inf), INSTALLFLAG_FORCE | INSTALLFLAG_NONINTERACTIVE, &restart))
            error = withoutRestart(lastError());
    }
    if (error != ERROR_SUCCESS) { // nothing half done
        removeDriver();
        distrust();
    }
    return int(error);
}

int DisplayInstall::update()
{
    bool there = false;
    if (const DWORD error = Devices().forEach([&there](HDEVINFO, SP_DEVINFO_DATA &) { there = true; return DWORD(ERROR_SUCCESS); }))
        return int(error);
    if (!there)
        return 0;
    QFile certificate(file("FloofyDisplay.cer"));
    if (!certificate.open(QIODevice::ReadOnly))
        return ERROR_FILE_NOT_FOUND;
    return isTrusted(certificate.readAll()) ? 0 : install();
}

int DisplayInstall::uninstall()
{
    const DWORD error = removeDriver();
    const DWORD left = distrust();
    return int(error != ERROR_SUCCESS ? error : left);
}
