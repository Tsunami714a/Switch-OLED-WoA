param([string]$Script = 'run_dump.ps1')
$ErrorActionPreference = 'Stop'
$log = 'C:\Users\Public\osenum\launchlog.txt'
function L($m) { "$(Get-Date -Format o) $m" | Out-File -Append -Encoding utf8 $log }

$code = @'
using System;
using System.Runtime.InteropServices;
public static class SessionLauncher {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct STARTUPINFO {
        public int cb; public string lpReserved; public string lpDesktop; public string lpTitle;
        public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
        public short wShowWindow, cbReserved2; public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }
    [DllImport("kernel32.dll")] public static extern uint WTSGetActiveConsoleSessionId();
    [DllImport("wtsapi32.dll", SetLastError = true)] public static extern bool WTSQueryUserToken(uint sessionId, out IntPtr token);
    [DllImport("advapi32.dll", SetLastError = true)] public static extern bool DuplicateTokenEx(IntPtr hExistingToken, uint dwDesiredAccess, IntPtr lpTokenAttributes, int ImpersonationLevel, int TokenType, out IntPtr phNewToken);
    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)] public static extern bool CreateProcessAsUserW(IntPtr hToken, string lpApplicationName, string lpCommandLine, IntPtr lpProcessAttributes, IntPtr lpThreadAttributes, bool bInheritHandles, uint dwCreationFlags, IntPtr lpEnvironment, string lpCurrentDirectory, ref STARTUPINFO lpStartupInfo, out PROCESS_INFORMATION lpProcessInformation);
    [DllImport("userenv.dll", SetLastError = true)] public static extern bool CreateEnvironmentBlock(out IntPtr lpEnvironment, IntPtr hToken, bool bInherit);
    [DllImport("userenv.dll", SetLastError = true)] public static extern bool DestroyEnvironmentBlock(IntPtr lpEnvironment);
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool CloseHandle(IntPtr hObject);
    public static string Launch(string cmd, string workdir) {
        uint session = WTSGetActiveConsoleSessionId();
        IntPtr token = IntPtr.Zero, dup = IntPtr.Zero, env = IntPtr.Zero;
        if (!WTSQueryUserToken(session, out token)) return "WTSQueryUserToken err=" + Marshal.GetLastWin32Error();
        if (!DuplicateTokenEx(token, 0xF01FF, IntPtr.Zero, 2, 1, out dup)) return "DuplicateTokenEx err=" + Marshal.GetLastWin32Error();
        bool envOk = CreateEnvironmentBlock(out env, dup, false);
        STARTUPINFO si = new STARTUPINFO(); si.cb = Marshal.SizeOf(typeof(STARTUPINFO)); si.lpDesktop = "winsta0\\default";
        PROCESS_INFORMATION pi;
        bool ok = CreateProcessAsUserW(dup, null, cmd, IntPtr.Zero, IntPtr.Zero, false, 0x00000400, envOk ? env : IntPtr.Zero, workdir, ref si, out pi);
        int err = Marshal.GetLastWin32Error();
        CloseHandle(token); CloseHandle(dup); if (envOk) DestroyEnvironmentBlock(env);
        if (!ok) return "CreateProcessAsUser err=" + err;
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        return "OK pid=" + pi.dwProcessId + " session=" + session;
    }
}
'@
Add-Type -TypeDefinition $code -Language CSharp
L "launcher start script=$Script"
$cmd = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\$Script"
try { $r = [SessionLauncher]::Launch($cmd, 'C:\Users\Public\osenum'); L "launch: $r" } catch { L "ERR: $($_.Exception.Message)" }
