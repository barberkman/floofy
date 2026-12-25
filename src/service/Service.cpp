#include "Service.h"

#include "platform/win/ServiceNames.h"

#include <string>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wtsapi32.h>

namespace {

constexpr DWORD kNoSession = 0xFFFFFFFF;
constexpr DWORD kRetryMs = 1000;

SERVICE_STATUS_HANDLE s_status = nullptr;
HANDLE s_stop = nullptr;           // set when the service must end
HANDLE s_sessionChanged = nullptr; // set when another session may have the screen now

void report(DWORD state)
{
    SERVICE_STATUS status = {};
    status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState = state;
    if (state == SERVICE_RUNNING)
        status.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_SESSIONCHANGE;
    SetServiceStatus(s_status, &status);
}

DWORD WINAPI onControl(DWORD control, DWORD, void *, void *)
{
    switch (control) {
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        report(SERVICE_STOP_PENDING);
        SetEvent(s_stop);
        return NO_ERROR;
    case SERVICE_CONTROL_SESSIONCHANGE:
        SetEvent(s_sessionChanged);
        return NO_ERROR;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    }
    return ERROR_CALL_NOT_IMPLEMENTED;
}

// Starts this program again as the helper, with our own SYSTEM rights but in that session.
// Returns its process, or null.
HANDLE startHelper(DWORD session, HANDLE job)
{
    HANDLE own = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &own))
        return nullptr;
    HANDLE token = nullptr;
    const BOOL copied = DuplicateTokenEx(own, TOKEN_ALL_ACCESS, nullptr, SecurityIdentification, TokenPrimary, &token);
    CloseHandle(own);
    if (!copied)
        return nullptr;

    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(exe) + L"\" --helper";
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW startup = { sizeof(startup) };
    startup.lpDesktop = desktop;
    PROCESS_INFORMATION process = {};
    const BOOL started = SetTokenInformation(token, TokenSessionId, &session, sizeof(session))
        && CreateProcessAsUserW(token, exe, command.data(), nullptr, nullptr, FALSE,
                                CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    CloseHandle(token);
    if (!started)
        return nullptr;
    // In the job before it runs, so it can never outlive the service.
    AssignProcessToJobObject(job, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    return process.hProcess;
}

void WINAPI serviceMain(DWORD, wchar_t **)
{
    s_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    s_sessionChanged = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    s_status = RegisterServiceCtrlHandlerExW(ServiceNames::kService, onControl, nullptr);
    report(SERVICE_RUNNING);

    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));

    HANDLE helper = nullptr;
    DWORD helperSession = kNoSession;
    const auto endHelper = [&] {
        if (!helper)
            return;
        TerminateProcess(helper, 0);
        WaitForSingleObject(helper, 5000);
        CloseHandle(helper);
        helper = nullptr;
    };

    while (WaitForSingleObject(s_stop, 0) != WAIT_OBJECT_0) {
        const DWORD session = WTSGetActiveConsoleSessionId();
        if (helper && session != helperSession)
            endHelper();
        if (!helper && session != kNoSession) {
            helper = startHelper(session, job);
            helperSession = session;
        }
        const HANDLE events[] = { s_stop, s_sessionChanged, helper };
        const DWORD result = WaitForMultipleObjects(helper ? 3 : 2, events, FALSE, helper ? INFINITE : kRetryMs);
        if (result == WAIT_OBJECT_0 + 2) { // the helper ended by itself
            CloseHandle(helper);
            helper = nullptr;
            WaitForSingleObject(s_stop, kRetryMs);
        }
    }
    endHelper();
    CloseHandle(job);
    report(SERVICE_STOPPED);
}

} // namespace

int Service::run()
{
    wchar_t name[] = L"FloofyService";
    const SERVICE_TABLE_ENTRYW table[] = { { name, serviceMain }, { nullptr, nullptr } };
    return StartServiceCtrlDispatcherW(table) ? 0 : int(GetLastError());
}
