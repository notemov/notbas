#pragma once
// Plain-text install/diagnostics log shared by the installer and the elevated notbas.exe CLI:
//   C:\ProgramData\NotBas\install_log.txt
// When an install misbehaves on someone else's PC, this one file tells what happened.
#include <windows.h>
#include <string>
#include "shared_state.h"
#include "version.h"

#define NOTBAS_INSTALL_LOG L"C:\\ProgramData\\NotBas\\install_log.txt"

inline void NotBasLog(const std::wstring& line) {
    CreateDirectoryW(NOTBAS_DATA_DIR, nullptr);
    HANDLE h = CreateFileW(NOTBAS_INSTALL_LOG, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    if (sz.QuadPart > 512 * 1024) {  // keep it small: start over when it grows past 512 KB
        CloseHandle(h);
        h = CreateFileW(NOTBAS_INSTALL_LOG, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t ts[64];
    swprintf_s(ts, L"%04u-%02u-%02u %02u:%02u:%02u [pid %lu] ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
               st.wSecond, GetCurrentProcessId());
    std::wstring w = std::wstring(ts) + line + L"\r\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n > 0) {
        std::string u(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &u[0], n, nullptr, nullptr);
        DWORD wr = 0;
        WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &wr, nullptr);
    }
    CloseHandle(h);
}

inline std::wstring NotBasWindowsVersion() {
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW vi{ sizeof(vi) };
    if (HMODULE nt = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(nt, "RtlGetVersion"))) fn(&vi);
    }
    DWORD ubr = 0, sz = sizeof(ubr);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD, nullptr, &ubr, &sz);
    return L"Windows " + std::to_wstring(vi.dwMajorVersion) + L"." + std::to_wstring(vi.dwMinorVersion) + L" build " +
           std::to_wstring(vi.dwBuildNumber) + L"." + std::to_wstring(ubr);
}

// True on ARM64 Windows: an x64 audio-effect DLL cannot be loaded by the native ARM64 audio engine there.
inline bool NotBasIsArm64Machine() {
    using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    auto fn = reinterpret_cast<IsWow64Process2Fn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2"));
    USHORT proc = 0, native = 0;
    if (fn && fn(GetCurrentProcess(), &proc, &native)) return native == IMAGE_FILE_MACHINE_ARM64;
    return false;
}
