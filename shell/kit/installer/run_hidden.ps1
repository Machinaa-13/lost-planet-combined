<#
Runs a program on a separate, never-shown Windows desktop (Installer, 2026-12-04), for GUI tests of Setup.exe: nothing it
or its children open (windows, consoles, even an error box) can appear in front of Chris or take the focus.

  powershell -File run_hidden.ps1 -Exe <program> [-Args "<command line args>"] [-Timeout <s>] [-Desktop <name>]

Waits for the program; prints its exit code and returns it (124 = timeout: the program is killed).
Screenshots: Setup.exe --script <file> draws itself into PNGs (DrawToBitmap), which works on the hidden desktop.
#>
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$Args = "",
    [int]$Timeout = 600,
    [string]$Desktop = "LPC-installer-test",
    [switch]$NormalPriority   # default: below normal (children inherit it), so a long test never slows Chris's game
)
$ErrorActionPreference = "Stop"
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class HiddenDesktop {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct STARTUPINFO {
        public int cb; public string lpReserved; public string lpDesktop; public string lpTitle;
        public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
        public short wShowWindow, cbReserved2; public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
    }
    [StructLayout(LayoutKind.Sequential)] struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateDesktop(string name, IntPtr device, IntPtr devmode, int flags, uint access, IntPtr sa);
    [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr h);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateProcess(string app, System.Text.StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags,
                                     IntPtr env, string dir, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr h, out uint code);
    [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr h, uint code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    public static int Run(string desktop, string exe, string args, string dir, int timeoutS, bool low, out int pid) {
        pid = 0;
        IntPtr d = CreateDesktop(desktop, IntPtr.Zero, IntPtr.Zero, 0, 0x10000000 /* GENERIC_ALL */, IntPtr.Zero);
        if (d == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
        try {
            var si = new STARTUPINFO(); si.cb = Marshal.SizeOf(si); si.lpDesktop = desktop;
            PROCESS_INFORMATION pi;
            var cmd = new System.Text.StringBuilder("\"" + exe + "\" " + args);
            if (!CreateProcess(null, cmd, IntPtr.Zero, IntPtr.Zero, false, low ? 0x4000u : 0u, IntPtr.Zero, dir, ref si, out pi))
                throw new System.ComponentModel.Win32Exception();
            pid = pi.dwProcessId;
            try {
                if (WaitForSingleObject(pi.hProcess, (uint)timeoutS * 1000) != 0) { TerminateProcess(pi.hProcess, 124); WaitForSingleObject(pi.hProcess, 5000); return 124; }
                uint code; GetExitCodeProcess(pi.hProcess, out code); return (int)code;
            } finally { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
        } finally { CloseDesktop(d); }
    }
}
'@
$full = (Resolve-Path $Exe).Path
$procId = 0
$rc = [HiddenDesktop]::Run($Desktop, $full, $Args, (Split-Path $full -Parent), $Timeout, (-not $NormalPriority), [ref]$procId)
Write-Output "pid $procId exit $rc"
exit $rc
