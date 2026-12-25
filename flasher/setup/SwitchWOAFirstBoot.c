// One-shot first-boot service: runs as SYSTEM after SAM initializes, enables
// the built-in Administrator and configures auto-logon before Winlogon logs on.
#include <windows.h>

static SERVICE_STATUS g_status;
static SERVICE_STATUS_HANDLE g_handle;

static void WINAPI Handler(DWORD control)
{
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        g_status.dwCurrentState = SERVICE_STOPPED;
        SetServiceStatus(g_handle, &g_status);
    }
}

static void WINAPI ServiceMain(DWORD argc, LPWSTR *argv)
{
    (void)argc; (void)argv;
    g_handle = RegisterServiceCtrlHandlerW(L"SwitchWOAFirstBoot", Handler);
    if (!g_handle) return;
    ZeroMemory(&g_status, sizeof(g_status));
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = SERVICE_START_PENDING;
    g_status.dwControlsAccepted = 0;
    g_status.dwCheckPoint = 0;
    g_status.dwWaitHint = 60000;
    SetServiceStatus(g_handle, &g_status);

    g_status.dwCurrentState = SERVICE_RUNNING;
    SetServiceStatus(g_handle, &g_status);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    ZeroMemory(&pi, sizeof(pi));
    wchar_t cmd[] = L"cmd.exe /c C:\\Windows\\Setup\\Scripts\\firstboot.cmd";
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 1800000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    g_status.dwCurrentState = SERVICE_STOPPED;
    SetServiceStatus(g_handle, &g_status);
}

int wmain(void)
{
    SERVICE_TABLE_ENTRYW table[] = {
        { L"SwitchWOAFirstBoot", ServiceMain },
        { NULL, NULL }
    };
    StartServiceCtrlDispatcherW(table);
    return 0;
}

