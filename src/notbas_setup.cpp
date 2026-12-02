#define INITGUID
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <sddl.h>
#include <aclapi.h>
#include <winsvc.h>
#include <tlhelp32.h>
#include <shlwapi.h>
#include <strsafe.h>
#include <string>
#include <vector>

#include "shared_state.h"
#include "version.h"
#include "install_log.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "uuid.lib")

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

static constexpr int RES_NOTBAS_EXE  = 101;
static constexpr int RES_NOTBAS_DLL  = 102;
static constexpr int RES_START_BAT   = 103;
static constexpr int RES_LICENSE_TXT = 104;
static constexpr int RES_LOGO_PNG    = 105;

static const wchar_t* INSTALL_DIR      = L"C:\\Program Files\\NotBas";
static const wchar_t* INST_EXE_PATH    = L"C:\\Program Files\\NotBas\\notbas.exe";
static const wchar_t* INST_DLL_PATH    = L"C:\\Program Files\\NotBas\\notbas_apo.dll";
static const wchar_t* INST_BAT_PATH    = L"C:\\Program Files\\NotBas\\NotBas_Baslat.bat";
static const wchar_t* INST_LIC_PATH    = L"C:\\Program Files\\NotBas\\LICENSE";
static const wchar_t* UNINST_EXE_PATH  = L"C:\\Program Files\\NotBas\\unins_notbas.exe";
static const wchar_t* REG_UNINST_KEY   = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NotBas";
static const wchar_t* REG_RUN_KEY      = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* SETUP_WND_CLASS  = L"NotBasV2SetupWnd";
static const wchar_t* SETUP_TITLE      = L"notbas v3 — Kurulum";
static constexpr UINT WM_SETUP_DONE    = WM_APP + 11;
static constexpr UINT_PTR TIMER_PROGRESS = 7;

std::wstring GetInstalledVersion() {
    HKEY h = nullptr;
    std::wstring v;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NotBas", 0, KEY_READ, &h) == ERROR_SUCCESS) {
        wchar_t buf[64]{};
        DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(h, L"DisplayVersion", nullptr, &type, reinterpret_cast<BYTE*>(buf), &sz) == ERROR_SUCCESS && type == REG_SZ) v = buf;
        RegCloseKey(h);
    }
    return v;
}

std::wstring DescribeInstallError(DWORD code) {
    switch (code) {
    case 10: return L"Kurulum için yönetici izni gereklidir.";
    case 11: return L"Program dosyaları C:\\Program Files\\NotBas konumuna yazılamadı (dosya kullanımda olabilir).";
    case 1223: return L"Yönetici izni verilmedi; kurulum iptal edildi.";
    case STILL_ACTIVE: return L"Kurulum çok uzun sürdü. Bilgisayarı yeniden başlatıp tekrar deneyin.";
    default: return L"Kurulum hatası (Kod: " + std::to_wstring(code) + L"). Ayrıntı: C:\\ProgramData\\NotBas\\install_log.txt";
    }
}

struct MicCandidate {
    std::wstring name;
    std::wstring guid;
};

bool LoadEmbeddedResource(int resId, const BYTE*& outPtr, DWORD& outSize) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hRes) return false;
    DWORD sz = SizeofResource(nullptr, hRes);
    HGLOBAL hMem = LoadResource(nullptr, hRes);
    if (!hMem || sz == 0) return false;
    const void* p = LockResource(hMem);
    if (!p) return false;
    outPtr = static_cast<const BYTE*>(p);
    outSize = sz;
    return true;
}

void TerminateLingeringAudiodg() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{ sizeof(pe) };
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"audiodg.exe") == 0) {
                HANDLE hProc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (hProc) {
                    TerminateProcess(hProc, 0);
                    WaitForSingleObject(hProc, 3000);
                    CloseHandle(hProc);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

void StopServiceAndDependents(SC_HANDLE hScm, const wchar_t* svcName, std::vector<std::wstring>& stoppedList) {
    SC_HANDLE hSvc = OpenServiceW(hScm, svcName, SERVICE_STOP | SERVICE_QUERY_STATUS | SERVICE_ENUMERATE_DEPENDENTS);
    if (!hSvc) return;
    DWORD needed = 0, count = 0;
    EnumDependentServicesW(hSvc, SERVICE_ACTIVE, nullptr, 0, &needed, &count);
    if (GetLastError() == ERROR_MORE_DATA && needed > 0) {
        std::vector<BYTE> depBuf(needed);
        if (EnumDependentServicesW(hSvc, SERVICE_ACTIVE, reinterpret_cast<LPENUM_SERVICE_STATUSW>(depBuf.data()), needed, &needed, &count)) {
            auto* deps = reinterpret_cast<LPENUM_SERVICE_STATUSW>(depBuf.data());
            for (DWORD i = 0; i < count; ++i) {
                StopServiceAndDependents(hScm, deps[i].lpServiceName, stoppedList);
            }
        }
    }
    SERVICE_STATUS ss{};
    if (QueryServiceStatus(hSvc, &ss) && ss.dwCurrentState != SERVICE_STOPPED) {
        ControlService(hSvc, SERVICE_CONTROL_STOP, &ss);
        ULONGLONG t0 = GetTickCount64();
        while (ss.dwCurrentState != SERVICE_STOPPED && (GetTickCount64() - t0) < 10000) {
            Sleep(120);
            if (!QueryServiceStatus(hSvc, &ss)) break;
        }
        bool exists = false;
        for (const auto& s : stoppedList) {
            if (_wcsicmp(s.c_str(), svcName) == 0) { exists = true; break; }
        }
        if (!exists) stoppedList.push_back(svcName);
    }
    CloseServiceHandle(hSvc);
}

std::vector<std::wstring> StopAudioEngineForUpgrade() {
    std::vector<std::wstring> stopped;
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
    if (hScm) {
        StopServiceAndDependents(hScm, L"AudioEndpointBuilder", stopped);
        CloseServiceHandle(hScm);
    }
    TerminateLingeringAudiodg();
    return stopped;
}

void StartAudioEngineAfterUpgrade(const std::vector<std::wstring>& stoppedServices) {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) return;
    auto startSvc = [&](const wchar_t* name) {
        SC_HANDLE hS = OpenServiceW(hScm, name, SERVICE_START | SERVICE_QUERY_STATUS);
        if (!hS) return;
        SERVICE_STATUS ss{};
        StartServiceW(hS, 0, nullptr);
        ULONGLONG t0 = GetTickCount64();
        while (QueryServiceStatus(hS, &ss) && ss.dwCurrentState != SERVICE_RUNNING && (GetTickCount64() - t0) < 10000) {
            Sleep(120);
        }
        CloseServiceHandle(hS);
    };
    startSvc(L"AudioEndpointBuilder");
    startSvc(L"Audiosrv");
    for (auto it = stoppedServices.rbegin(); it != stoppedServices.rend(); ++it) {
        if (_wcsicmp(it->c_str(), L"AudioEndpointBuilder") != 0 && _wcsicmp(it->c_str(), L"Audiosrv") != 0) {
            startSvc(it->c_str());
        }
    }
    CloseServiceHandle(hScm);
}

bool WriteResourceToFile(int resId, const wchar_t* destPath, DWORD* outWinErr = nullptr) {
    const BYTE* ptr = nullptr;
    DWORD sz = 0;
    if (!LoadEmbeddedResource(resId, ptr, sz)) {
        if (outWinErr) *outWinErr = ERROR_RESOURCE_DATA_NOT_FOUND;
        return false;
    }

    std::wstring oldPath = std::wstring(destPath) + L".old";
    DeleteFileW(oldPath.c_str());
    SetFileAttributesW(destPath, FILE_ATTRIBUTE_NORMAL);

    HANDLE hFile = CreateFileW(destPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED || err == ERROR_USER_MAPPED_FILE) {
            if (MoveFileExW(destPath, oldPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                MoveFileExW(oldPath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
                hFile = CreateFileW(destPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                err = (hFile == INVALID_HANDLE_VALUE) ? GetLastError() : 0;
            }
        }
        if (hFile == INVALID_HANDLE_VALUE) {
            if (outWinErr) *outWinErr = err;
            return false;
        }
    }
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, ptr, sz, &written, nullptr);
    DWORD wrErr = ok ? 0 : GetLastError();
    CloseHandle(hFile);
    if (outWinErr) *outWinErr = wrErr;
    return ok && written == sz;
}

bool ApplySddlToPath(const wchar_t* path, const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR pSD = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &pSD, nullptr)) return false;
    BOOL present = FALSE, defaulted = FALSE;
    PACL pDacl = nullptr;
    bool ok = false;
    if (GetSecurityDescriptorDacl(pSD, &present, &pDacl, &defaulted) && present) {
        DWORD res = SetNamedSecurityInfoW(
            const_cast<LPWSTR>(path), SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
            nullptr, nullptr, pDacl, nullptr);
        ok = (res == ERROR_SUCCESS);
    }
    LocalFree(pSD);
    return ok;
}

void TerminateRunningNotBas() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{ sizeof(pe) };
    DWORD selfPid = GetCurrentProcessId();
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == selfPid) continue;
            if (_wcsicmp(pe.szExeFile, L"notbas.exe") == 0 || _wcsicmp(pe.szExeFile, L"notmod.exe") == 0) {
                HANDLE hProc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (hProc) {
                    TerminateProcess(hProc, 0);
                    WaitForSingleObject(hProc, 3000);
                    CloseHandle(hProc);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

std::wstring ExtractGuidFromEndpointId(const std::wstring& id) {
    size_t lastDot = id.find_last_of(L'.');
    if (lastDot != std::wstring::npos && lastDot + 1 < id.size()) {
        std::wstring g = id.substr(lastDot + 1);
        if (!g.empty() && g.front() == L'{' && g.back() == L'}') return g;
    }
    return id;
}

std::vector<MicCandidate> GetCaptureMics(MicCandidate* outDefault = nullptr, MicCandidate* outComm = nullptr) {
    std::vector<MicCandidate> list;
    IMMDeviceEnumerator* pEnum = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pEnum))) || !pEnum) return list;

    auto readDev = [](IMMDevice* pDev) -> MicCandidate {
        MicCandidate mc;
        LPWSTR pId = nullptr;
        if (SUCCEEDED(pDev->GetId(&pId)) && pId) {
            mc.guid = ExtractGuidFromEndpointId(pId);
            CoTaskMemFree(pId);
        }
        IPropertyStore* ps = nullptr;
        if (SUCCEEDED(pDev->OpenPropertyStore(STGM_READ, &ps)) && ps) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                mc.name = pv.pwszVal;
            }
            PropVariantClear(&pv);
            ps->Release();
        }
        return mc;
    };

    if (outDefault) {
        IMMDevice* pDef = nullptr;
        if (SUCCEEDED(pEnum->GetDefaultAudioEndpoint(eCapture, eConsole, &pDef)) && pDef) {
            *outDefault = readDev(pDef);
            pDef->Release();
        }
    }
    if (outComm) {
        IMMDevice* pComm = nullptr;
        if (SUCCEEDED(pEnum->GetDefaultAudioEndpoint(eCapture, eCommunications, &pComm)) && pComm) {
            *outComm = readDev(pComm);
            pComm->Release();
        }
    }

    IMMDeviceCollection* pCol = nullptr;
    if (SUCCEEDED(pEnum->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &pCol)) && pCol) {
        UINT cnt = 0;
        pCol->GetCount(&cnt);
        for (UINT i = 0; i < cnt; ++i) {
            IMMDevice* pDev = nullptr;
            if (SUCCEEDED(pCol->Item(i, &pDev)) && pDev) {
                list.push_back(readDev(pDev));
                pDev->Release();
            }
        }
        pCol->Release();
    }
    pEnum->Release();
    return list;
}

void ConfigureUserAutostart(bool enable) {
    HKEY hRun = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hRun, nullptr) == ERROR_SUCCESS) {
        if (enable) {
            std::wstring cmd = std::wstring(L"\"") + INST_EXE_PATH + L"\" --tray";
            RegSetValueExW(hRun, L"NotBas", 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
        } else {
            RegDeleteValueW(hRun, L"NotBas");
        }
        RegCloseKey(hRun);
    }
}

bool CreateShortcut(const std::wstring& lnkPath, const std::wstring& targetPath, const std::wstring& args, const std::wstring& workDir, const std::wstring& desc) {
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&psl))) || !psl) {
        return false;
    }
    psl->SetPath(targetPath.c_str());
    if (!args.empty()) psl->SetArguments(args.c_str());
    if (!workDir.empty()) psl->SetWorkingDirectory(workDir.c_str());
    if (!desc.empty()) psl->SetDescription(desc.c_str());
    psl->SetIconLocation(targetPath.c_str(), 0);

    IPersistFile* ppf = nullptr;
    bool ok = false;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

bool RunChildAndWait(const std::wstring& exePath, const std::wstring& args, DWORD& outExitCode, DWORD timeoutMs = 180000) {
    std::wstring cmdLine = L"\"" + exePath + L"\" " + args;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exePath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, INSTALL_DIR, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, timeoutMs);
    outExitCode = 1;
    GetExitCodeProcess(pi.hProcess, &outExitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

std::wstring GetDesktopShortcutPath() {
    wchar_t path[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_DESKTOPDIRECTORY, nullptr, 0, path))) {
        return std::wstring(path) + L"\\notbas.lnk";
    }
    return L"";
}

std::wstring GetStartMenuDirPath() {
    wchar_t path[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_PROGRAMS, nullptr, 0, path))) {
        return std::wstring(path) + L"\\notbas";
    }
    return L"";
}

int VerifyEmbeddedResources() {
    const BYTE* p = nullptr;
    DWORD s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0;
    if (!LoadEmbeddedResource(RES_NOTBAS_EXE,  p, s1) || s1 < 100000) return 1;
    if (!LoadEmbeddedResource(RES_NOTBAS_DLL,  p, s2) || s2 < 50000) return 2;
    if (!LoadEmbeddedResource(RES_START_BAT,   p, s3) || s3 < 10) return 3;
    if (!LoadEmbeddedResource(RES_LICENSE_TXT, p, s4) || s4 < 400) return 4;
    if (!LoadEmbeddedResource(RES_LOGO_PNG,    p, s5) || s5 < 1000) return 5;
    return 0;
}

int ExtractToDirectory(const std::wstring& dir) {
    CreateDirectoryW(dir.c_str(), nullptr);
    if (!WriteResourceToFile(RES_NOTBAS_EXE,  (dir + L"\\notbas.exe").c_str())) return 1;
    if (!WriteResourceToFile(RES_NOTBAS_DLL,  (dir + L"\\notbas_apo.dll").c_str())) return 2;
    if (!WriteResourceToFile(RES_START_BAT,   (dir + L"\\NotBas_Baslat.bat").c_str())) return 3;
    if (!WriteResourceToFile(RES_LICENSE_TXT, (dir + L"\\LICENSE").c_str())) return 4;
    return 0;
}

int TestLockedReplace(const std::wstring& dir) {
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring dllPath = dir + L"\\notbas_apo.dll";
    DWORD err = 0;
    if (!WriteResourceToFile(RES_NOTBAS_DLL, dllPath.c_str(), &err)) return 1;

    // Hold shared read+delete lock (identical to LoadLibrary/audiodg mapping semantics)
    HANDLE hLock = CreateFileW(dllPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hLock == INVALID_HANDLE_VALUE) return 2;

    bool replaced = WriteResourceToFile(RES_NOTBAS_DLL, dllPath.c_str(), &err);
    CloseHandle(hLock);
    DeleteFileW((dllPath + L".old").c_str());
    return replaced ? 0 : 3;
}

int PerformElevatedInstall(bool mkDesktop, bool mkStartMenu, bool autoConnectMic, std::wstring& outErr) {
    if (!IsUserAnAdmin()) {
        outErr = L"Kurulum için yönetici izni gereklidir.";
        return 10;
    }
    NotBasLog(L"=== setup " NOTBAS_VERSION_WSTR L" install start (" + NotBasWindowsVersion() + L", previous: " +
              (GetInstalledVersion().empty() ? std::wstring(L"none") : GetInstalledVersion()) + L")");

    TerminateRunningNotBas();
    Sleep(200);

    // Unload existing notbas_apo.dll from audiodg.exe cleanly before overwriting
    std::vector<std::wstring> stoppedAudio;
    if (GetFileAttributesW(INST_DLL_PATH) != INVALID_FILE_ATTRIBUTES) {
        stoppedAudio = StopAudioEngineForUpgrade();
    }

    CreateDirectoryW(INSTALL_DIR, nullptr);
    DWORD ioErr = 0;
    if (!WriteResourceToFile(RES_NOTBAS_EXE,  INST_EXE_PATH, &ioErr) ||
        !WriteResourceToFile(RES_NOTBAS_DLL,  INST_DLL_PATH, &ioErr) ||
        !WriteResourceToFile(RES_START_BAT,   INST_BAT_PATH, &ioErr) ||
        !WriteResourceToFile(RES_LICENSE_TXT, INST_LIC_PATH, &ioErr)) {
        if (!stoppedAudio.empty()) StartAudioEngineAfterUpgrade(stoppedAudio);
        outErr = L"Program dosyaları C:\\Program Files\\NotBas konumuna yazılamadı (Win32 Hata: " + std::to_wstring(ioErr) + L").";
        NotBasLog(L"file copy failed, win32 error " + std::to_wstring(ioErr));
        return 11;
    }
    NotBasLog(L"program files written");

    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    if (_wcsicmp(selfPath, UNINST_EXE_PATH) != 0) {
        if (!CopyFileW(selfPath, UNINST_EXE_PATH, FALSE)) {
            std::wstring oldUn = std::wstring(UNINST_EXE_PATH) + L".old";
            DeleteFileW(oldUn.c_str());
            MoveFileExW(UNINST_EXE_PATH, oldUn.c_str(), MOVEFILE_REPLACE_EXISTING);
            MoveFileExW(oldUn.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            CopyFileW(selfPath, UNINST_EXE_PATH, FALSE);
        }
    }

    ApplySddlToPath(INSTALL_DIR, L"D:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICI;GRGX;;;LS)(A;OICI;GRGX;;;BU)(A;OICI;GRGX;;;AC)(A;OICI;GRGX;;;S-1-15-2-2)");
    ApplySddlToPath(INST_DLL_PATH, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGX;;;LS)(A;;GRGX;;;BU)(A;;GRGX;;;AC)(A;;GRGX;;;S-1-15-2-2)");

    CreateDirectoryW(NOTBAS_DATA_DIR, nullptr);
    ApplySddlToPath(NOTBAS_DATA_DIR, L"D:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICI;GRGWGX;;;LS)(A;OICI;GRGWGX;;;BU)(A;OICI;GRGWGX;;;AC)(A;OICI;GRGWGX;;;S-1-15-2-2)");

    if (!stoppedAudio.empty()) {
        StartAudioEngineAfterUpgrade(stoppedAudio);
        Sleep(300);
    }

    if (autoConnectMic) {
        // Every active microphone in one pass, so whichever mic the user picks in Discord/OBS/a game works.
        DWORD rc = 0;
        if (!RunChildAndWait(INST_EXE_PATH, L"--install-all --quiet", rc, 240000) || rc != 0) {
            outErr = L"Mikrofon ses motoruna otomatik bağlanamadı (Kod: " + std::to_wstring(rc) + L").\nKurulumdan sonra uygulama içinden 'Mikrofona Bağla' diyebilirsiniz.";
            NotBasLog(L"auto-connect returned " + std::to_wstring(rc));
        }
    }

    if (mkDesktop) {
        std::wstring lnk = GetDesktopShortcutPath();
        if (!lnk.empty()) {
            CreateShortcut(lnk, INST_EXE_PATH, L"", INSTALL_DIR, L"notbas v3 — Gerçek Zamanlı Mikrofon Ses, Bas & Ses Değiştirici Stüdyosu");
        }
    }
    if (mkStartMenu) {
        std::wstring smDir = GetStartMenuDirPath();
        if (!smDir.empty()) {
            CreateDirectoryW(smDir.c_str(), nullptr);
            CreateShortcut(smDir + L"\\notbas.lnk", INST_EXE_PATH, L"", INSTALL_DIR, L"notbas v3");
            CreateShortcut(smDir + L"\\notbas Kaldır.lnk", UNINST_EXE_PATH, L"--uninstall", INSTALL_DIR, L"notbas v3 Kaldır");
        }
    }

    HKEY hUninst = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, REG_UNINST_KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &hUninst, nullptr) == ERROR_SUCCESS) {
        auto setStr = [&](const wchar_t* name, const std::wstring& val) {
            RegSetValueExW(hUninst, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
        };
        auto setDword = [&](const wchar_t* name, DWORD v) {
            RegSetValueExW(hUninst, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        };
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t dateStr[16];
        StringCchPrintfW(dateStr, 16, L"%04u%02u%02u", st.wYear, st.wMonth, st.wDay);

        DWORD totalBytes = 0;
        for (int id : { RES_NOTBAS_EXE, RES_NOTBAS_DLL, RES_START_BAT, RES_LICENSE_TXT }) {
            const BYTE* p = nullptr;
            DWORD s = 0;
            if (LoadEmbeddedResource(id, p, s)) totalBytes += s;
        }
        wchar_t selfExe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, selfExe, MAX_PATH);
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(selfExe, GetFileExInfoStandard, &fad)) totalBytes += fad.nFileSizeLow;

        setStr(L"DisplayName", L"notbas");
        setStr(L"DisplayVersion", NOTBAS_VERSION_WSTR);
        setDword(L"VersionMajor", NOTBAS_VER_MAJOR);
        setDword(L"VersionMinor", NOTBAS_VER_MINOR);
        setStr(L"Publisher", L"notemov");
        setStr(L"InstallDate", dateStr);
        setStr(L"InstallLocation", INSTALL_DIR);
        setStr(L"DisplayIcon", INST_EXE_PATH);
        setStr(L"UninstallString", std::wstring(L"\"") + UNINST_EXE_PATH + L"\" --uninstall");
        setStr(L"QuietUninstallString", std::wstring(L"\"") + UNINST_EXE_PATH + L"\" --do-uninstall");
        setStr(L"URLInfoAbout", L"https://github.com/notemov/notbas");
        setStr(L"URLUpdateInfo", L"https://github.com/notemov/notbas/releases/latest");
        setDword(L"NoModify", 1);
        setDword(L"NoRepair", 1);
        setDword(L"EstimatedSize", totalBytes / 1024);
        RegCloseKey(hUninst);
    }

    NotBasLog(L"=== install finished OK");
    return 0;
}

int PerformElevatedUninstall() {
    if (!IsUserAnAdmin()) return 10;

    TerminateRunningNotBas();
    Sleep(200);

    // One pass over every endpoint (also unplugged mics), a single audio-service restart,
    // COM/APO unregistration and restoration of the protected-audiodg policy.
    if (GetFileAttributesW(INST_EXE_PATH) != INVALID_FILE_ATTRIBUTES) {
        DWORD rc = 0;
        if (!RunChildAndWait(INST_EXE_PATH, L"--uninstall-all --quiet", rc) || rc != 0) {
            // Fallback for an older notbas.exe without --uninstall-all
            auto mics = GetCaptureMics();
            for (const auto& m : mics) {
                DWORD rc2 = 0;
                RunChildAndWait(INST_EXE_PATH, L"--uninstall-guid \"" + m.guid + L"\" --quiet", rc2);
            }
        }
    }

    std::wstring deskLnk = GetDesktopShortcutPath();
    if (!deskLnk.empty()) DeleteFileW(deskLnk.c_str());

    std::wstring smDir = GetStartMenuDirPath();
    if (!smDir.empty()) {
        DeleteFileW((smDir + L"\\notbas.lnk").c_str());
        DeleteFileW((smDir + L"\\notbas Kaldır.lnk").c_str());
        RemoveDirectoryW(smDir.c_str());
    }

    RegDeleteTreeW(HKEY_LOCAL_MACHINE, REG_UNINST_KEY);

    // Engine state, per-mic registry backups and logs (all already restored by --uninstall-all).
    std::wstring dataGlob = std::wstring(NOTBAS_DATA_DIR) + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(dataGlob.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                DeleteFileW((std::wstring(NOTBAS_DATA_DIR) + L"\\" + fd.cFileName).c_str());
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }
    RemoveDirectoryW(NOTBAS_DATA_DIR);

    // Delayed removal of C:\Program Files\NotBas: retries for up to ~2 minutes until the
    // uninstaller (which lives in that folder) has exited.
    std::wstring dir = INSTALL_DIR;
    std::wstring cmd = L"cmd.exe /d /c \"for /l %i in (1,1,60) do @(if exist \"" + dir + L"\" (rmdir /s /q \"" + dir +
                       L"\" 2>nul & ping -n 3 127.0.0.1 >nul))\"";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, L"C:\\", &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    return 0;
}

// ── Modern GDI+ Setup Wizard ──────────────────────────────────────────────────

void AddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

void FillRoundRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, const Gdiplus::Color& fill, const Gdiplus::Color* border = nullptr) {
    Gdiplus::GraphicsPath path;
    AddRoundRect(path, x, y, w, h, r);
    Gdiplus::SolidBrush br(fill);
    g.FillPath(&br, &path);
    if (border) {
        Gdiplus::Pen pen(*border, 1.0f);
        g.DrawPath(&pen, &path);
    }
}

Gdiplus::Image* LoadEmbeddedLogoImage(HINSTANCE hInst, int resId) {
    const BYTE* ptr = nullptr;
    DWORD sz = 0;
    if (!LoadEmbeddedResource(resId, ptr, sz)) return nullptr;
    IStream* pStream = SHCreateMemStream(ptr, sz);
    if (!pStream) return nullptr;
    Gdiplus::Image* img = Gdiplus::Image::FromStream(pStream, FALSE);
    pStream->Release();
    if (img && img->GetLastStatus() != Gdiplus::Ok) {
        delete img;
        return nullptr;
    }
    return img;
}

class NotBasSetupWindow {
public:
    bool Init(HINSTANCE hInst) {
        m_hInst = hInst;
        Gdiplus::GdiplusStartupInput gsi;
        Gdiplus::GdiplusStartup(&m_gdipToken, &gsi, nullptr);
        m_hIcon      = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0));
        m_hSmallIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0));
        m_pLogoImg   = LoadEmbeddedLogoImage(hInst, RES_LOGO_PNG);

        MicCandidate def{};
        auto mics = GetCaptureMics(&def);
        if (!def.name.empty()) m_detectedMic = def.name;
        else if (!mics.empty()) m_detectedMic = mics[0].name;
        else m_detectedMic = L"Aktif mikrofon bulunamadı (kurulum sonrası seçilebilir)";

        m_installedVersion = GetInstalledVersion();
        if (NotBasIsArm64Machine()) {
            m_statusText = L"⚠ Bu bilgisayar ARM işlemcili: notbas ses motoru şu an yalnızca Intel/AMD (x64) işlemcilerde çalışır.";
        } else if (!m_installedVersion.empty()) {
            m_statusText = (m_installedVersion == NOTBAS_VERSION_WSTR)
                ? L"notbas " NOTBAS_VERSION_WSTR L" zaten kurulu — yeniden kurulacak (ayarlarınız korunur)."
                : L"Mevcut sürüm v" + m_installedVersion + L" bulundu → v" NOTBAS_VERSION_WSTR L" sürümüne yükseltilecek (ayarlarınız korunur).";
        }

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc   = StaticWndProc;
        wc.hInstance     = hInst;
        wc.lpszClassName = SETUP_WND_CLASS;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon         = m_hIcon ? m_hIcon : LoadIconW(nullptr, IDI_APPLICATION);
        wc.hIconSm       = m_hSmallIcon ? m_hSmallIcon : wc.hIcon;
        RegisterClassExW(&wc);

        RECT wr{ 0, 0, WND_W, WND_H };
        DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRect(&wr, style, FALSE);
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

        m_hwnd = CreateWindowExW(0, wc.lpszClassName, SETUP_TITLE, style, sx, sy, w, h, nullptr, nullptr, hInst, this);
        if (!m_hwnd) return false;
        BOOL dark = TRUE;
        DwmSetWindowAttribute(m_hwnd, 20, &dark, sizeof(dark));
        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);
        return true;
    }

    int Run() {
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }

    ~NotBasSetupWindow() {
        if (m_pLogoImg) { delete m_pLogoImg; m_pLogoImg = nullptr; }
        if (m_hSmallIcon) DestroyIcon(m_hSmallIcon);
        if (m_hIcon) DestroyIcon(m_hIcon);
        if (m_gdipToken) Gdiplus::GdiplusShutdown(m_gdipToken);
    }

private:
    static constexpr int WND_W = 540;
    static constexpr int WND_H = 468;

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        NotBasSetupWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            self = reinterpret_cast<NotBasSetupWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        } else {
            self = reinterpret_cast<NotBasSetupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        return self ? self->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            OnPaint();
            return 0;
        case WM_MOUSEMOVE:
            OnMouseMove(static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
            return 0;
        case WM_LBUTTONDOWN:
            OnMouseDown(static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && m_hoverId != 0 && !m_installing) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_TIMER:
            if (wp == TIMER_PROGRESS && m_installing) {
                // Ease towards 92 % while the elevated installer works; the real result completes it.
                m_progress += (0.92f - m_progress) * 0.012f;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_SETUP_DONE:
            OnInstallFinished(static_cast<DWORD>(wp));
            return 0;
        case WM_CLOSE:
            if (m_installing) return 0;   // never abandon a half-finished install
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(m_hwnd, msg, wp, lp);
    }

    struct InstallJob {
        HWND hwnd = nullptr;
        HANDLE hProcess = nullptr;   // elevated child, or null when installing in-process
        bool desktop = true, startMenu = true, autoMic = true;
    };

    static DWORD WINAPI InstallThread(LPVOID param) {
        auto* job = static_cast<InstallJob*>(param);
        DWORD code = 1;
        if (job->hProcess) {
            if (WaitForSingleObject(job->hProcess, 240000) == WAIT_OBJECT_0) GetExitCodeProcess(job->hProcess, &code);
            CloseHandle(job->hProcess);
        } else {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            std::wstring err;
            code = static_cast<DWORD>(PerformElevatedInstall(job->desktop, job->startMenu, job->autoMic, err));
            CoUninitialize();
        }
        PostMessageW(job->hwnd, WM_SETUP_DONE, code, 0);
        delete job;
        return 0;
    }

    RECT RcChkDesktop()   const { return { 24, 186, 504, 216 }; }
    RECT RcChkStartMenu() const { return { 24, 218, 504, 248 }; }
    RECT RcChkAutoMic()   const { return { 24, 250, 504, 280 }; }
    RECT RcChkAutostart() const { return { 24, 282, 504, 312 }; }
    RECT RcChkLaunch()    const { return { 24, 314, 504, 344 }; }
    RECT RcBtnInstall()   const { return { 24, 392, 360, 440 }; }
    RECT RcBtnCancel()    const { return { 374, 392, 516, 440 }; }

    void OnMouseMove(int x, int y) {
        POINT pt{ x, y };
        int h = 0;
        if (PtInRect(&RcBtnInstall(), pt)) h = 1;
        else if (PtInRect(&RcBtnCancel(), pt)) h = 2;
        else if (PtInRect(&RcChkDesktop(), pt)) h = 3;
        else if (PtInRect(&RcChkStartMenu(), pt)) h = 4;
        else if (PtInRect(&RcChkAutoMic(), pt)) h = 5;
        else if (PtInRect(&RcChkAutostart(), pt)) h = 6;
        else if (PtInRect(&RcChkLaunch(), pt)) h = 7;
        if (h != m_hoverId) {
            m_hoverId = h;
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }

    void OnMouseDown(int x, int y) {
        if (m_installing) return;
        POINT pt{ x, y };
        if (PtInRect(&RcChkDesktop(), pt))   { m_mkDesktop = !m_mkDesktop; InvalidateRect(m_hwnd, nullptr, FALSE); }
        else if (PtInRect(&RcChkStartMenu(), pt)) { m_mkStartMenu = !m_mkStartMenu; InvalidateRect(m_hwnd, nullptr, FALSE); }
        else if (PtInRect(&RcChkAutoMic(), pt))   { m_autoMic = !m_autoMic; InvalidateRect(m_hwnd, nullptr, FALSE); }
        else if (PtInRect(&RcChkAutostart(), pt)) { m_autostart = !m_autostart; InvalidateRect(m_hwnd, nullptr, FALSE); }
        else if (PtInRect(&RcChkLaunch(), pt))    { m_launchAfter = !m_launchAfter; InvalidateRect(m_hwnd, nullptr, FALSE); }
        else if (PtInRect(&RcBtnCancel(), pt))    { DestroyWindow(m_hwnd); }
        else if (PtInRect(&RcBtnInstall(), pt))   { RunInstallFlow(); }
    }

    // The window stays responsive: the (elevated) install runs on a worker thread and reports back
    // with WM_SETUP_DONE while a timer animates the progress bar.
    void RunInstallFlow() {
        m_installing = true;
        m_progress = 0.08f;
        m_statusText = L"Kurulum hazırlanıyor... Lütfen yönetici iznini onaylayın.";
        InvalidateRect(m_hwnd, nullptr, FALSE);
        UpdateWindow(m_hwnd);

        auto* job = new InstallJob();
        job->hwnd = m_hwnd;
        job->desktop = m_mkDesktop;
        job->startMenu = m_mkStartMenu;
        job->autoMic = m_autoMic;

        if (!IsUserAnAdmin()) {
            wchar_t selfPath[MAX_PATH]{};
            GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
            std::wstring args = L"--do-install ";
            args += (m_mkDesktop ? L"1 " : L"0 ");
            args += (m_mkStartMenu ? L"1 " : L"0 ");
            args += (m_autoMic ? L"1" : L"0");

            SHELLEXECUTEINFOW sei{ sizeof(sei) };
            sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOZONECHECKS;
            sei.hwnd = m_hwnd;
            sei.lpVerb = L"runas";
            sei.lpFile = selfPath;
            sei.lpParameters = args.c_str();
            sei.nShow = SW_HIDE;
            if (!ShellExecuteExW(&sei) || !sei.hProcess) {
                delete job;
                m_installing = false;
                m_progress = 0.0f;
                m_statusText = L"Kurulum iptal edildi (yönetici izni verilmedi).";
                InvalidateRect(m_hwnd, nullptr, FALSE);
                return;
            }
            job->hProcess = sei.hProcess;
        }

        m_progress = 0.25f;
        m_statusText = m_installedVersion.empty()
            ? L"notbas kuruluyor ve ses motoru mikrofona bağlanıyor..."
            : L"notbas yükseltiliyor, ses motoru güncelleniyor ve mikrofona bağlanıyor...";
        SetTimer(m_hwnd, TIMER_PROGRESS, 30, nullptr);
        InvalidateRect(m_hwnd, nullptr, FALSE);

        HANDLE hThread = CreateThread(nullptr, 0, InstallThread, job, 0, nullptr);
        if (hThread) CloseHandle(hThread);
        else InstallThread(job);
    }

    void OnInstallFinished(DWORD exitCode) {
        KillTimer(m_hwnd, TIMER_PROGRESS);
        m_installing = false;
        if (exitCode == 0) {
            ConfigureUserAutostart(m_autostart);
            m_progress = 1.0f;
            if (m_launchAfter) {
                ShellExecuteW(nullptr, L"open", INST_EXE_PATH, nullptr, INSTALL_DIR, SW_SHOWNORMAL);
                DestroyWindow(m_hwnd);
                return;
            }
            m_statusText = L"✓ Kurulum tamamlandı! Masaüstünden notbas'ı başlatabilirsiniz.";
        } else {
            m_progress = 0.0f;
            m_statusText = DescribeInstallError(exitCode);
        }
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void OnPaint() {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(m_hwnd, &ps);
        HDC mdc = CreateCompatibleDC(hdc);
        HBITMAP hbmp = CreateCompatibleBitmap(hdc, WND_W, WND_H);
        HGDIOBJ old = SelectObject(mdc, hbmp);

        {
            Gdiplus::Graphics g(mdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            Gdiplus::SolidBrush bg({ 255, 11, 16, 29 });
            g.FillRectangle(&bg, 0, 0, WND_W, WND_H);

            Gdiplus::FontFamily ff(L"Segoe UI");
            Gdiplus::Font fTitle(&ff, 20, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fSub(&ff, 12, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fCard(&ff, 13, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fBtn(&ff, 14, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

            Gdiplus::SolidBrush whiteBr({ 255, 248, 250, 252 });
            Gdiplus::SolidBrush subBr({ 255, 148, 163, 184 });
            Gdiplus::SolidBrush accentBr({ 255, 56, 189, 248 });

            Gdiplus::StringFormat sfC;
            sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
            sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);

            if (m_pLogoImg) {
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(m_pLogoImg, 24.0f, 20.0f, 44.0f, 44.0f);
            } else {
                Gdiplus::GraphicsPath lp;
                AddRoundRect(lp, 24, 20, 44, 44, 12);
                Gdiplus::LinearGradientBrush lgrad(Gdiplus::Point(24, 20), Gdiplus::Point(68, 64),
                    Gdiplus::Color(255, 16, 185, 129), Gdiplus::Color(255, 99, 102, 241));
                g.FillPath(&lgrad, &lp);
                g.DrawString(L"N", -1, &fTitle, Gdiplus::RectF(24, 20, 44, 44), &sfC, &whiteBr);
            }

            g.DrawString(L"notbas v3 Kurulum Sihirbazı", -1, &fTitle, Gdiplus::PointF(80, 18), &whiteBr);
            g.DrawString(L"Sürüm " NOTBAS_VERSION_WSTR L"  •  Sanal Mikrofonsuz  •  Bas, Efekt & Ses Değiştirici", -1, &fSub, Gdiplus::PointF(81, 44), &subBr);

            Gdiplus::Color cardBg(255, 20, 28, 47);
            Gdiplus::Color cardBr(255, 38, 51, 77);
            FillRoundRect(g, 24, 82, 492, 92, 12, cardBg, &cardBr);
            g.DrawString(L"Kurulum Hedefi ve Algılanan Mikrofon", -1, &fCard, Gdiplus::PointF(40, 94), &whiteBr);
            g.DrawString((std::wstring(L"Klasör: ") + INSTALL_DIR).c_str(), -1, &fSub, Gdiplus::PointF(40, 118), &subBr);
            g.DrawString((std::wstring(L"Mikrofon: ") + m_detectedMic).c_str(), -1, &fSub, Gdiplus::RectF(40, 140, 460, 22), nullptr, &accentBr);

            auto drawChk = [&](RECT r, bool checked, const wchar_t* label, int id) {
                bool hov = (m_hoverId == id);
                Gdiplus::Color chkBg = checked ? Gdiplus::Color(255, 99, 102, 241) : Gdiplus::Color(255, 20, 28, 47);
                Gdiplus::Color chkBorder = hov ? Gdiplus::Color(255, 129, 140, 248) : Gdiplus::Color(255, 51, 65, 85);
                FillRoundRect(g, static_cast<float>(r.left), static_cast<float>(r.top + 4), 20, 20, 5, chkBg, &chkBorder);
                if (checked) {
                    g.DrawString(L"✓", -1, &fCard, Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + 3), 20, 20), &sfC, &whiteBr);
                }
                g.DrawString(label, -1, &fSub, Gdiplus::PointF(static_cast<float>(r.left + 30), static_cast<float>(r.top + 5)), &whiteBr);
            };

            drawChk(RcChkDesktop(),   m_mkDesktop,   L"Masaüstüne kısayol oluştur", 3);
            drawChk(RcChkStartMenu(), m_mkStartMenu, L"Başlat Menüsü'ne ve Program Ekle/Kaldır'a ekle", 4);
            drawChk(RcChkAutoMic(),   m_autoMic,     L"Varsayılan mikrofonlara ses motorunu otomatik bağla", 5);
            drawChk(RcChkAutostart(), m_autostart,   L"Windows açılışında sistem tepsisinde başlat", 6);
            drawChk(RcChkLaunch(),    m_launchAfter, L"Kurulum tamamlanınca notbas'ı otomatik aç", 7);

            FillRoundRect(g, 24, 372, 492, 6, 3, { 255, 20, 28, 47 });
            if (m_progress > 0.0f) {
                FillRoundRect(g, 24, 372, 492.0f * m_progress, 6, 3, { 255, 16, 185, 129 });
            }
            if (!m_statusText.empty()) {
                Gdiplus::SolidBrush stBr({ 255, 52, 211, 153 });
                g.DrawString(m_statusText.c_str(), -1, &fSub, Gdiplus::PointF(24, 349), &stBr);
            }

            RECT ri = RcBtnInstall(), rc = RcBtnCancel();
            FillRoundRect(g, static_cast<float>(ri.left), static_cast<float>(ri.top), static_cast<float>(ri.right - ri.left), static_cast<float>(ri.bottom - ri.top), 11,
                m_hoverId == 1 ? Gdiplus::Color(255, 5, 150, 105) : Gdiplus::Color(255, 16, 185, 129));
            const wchar_t* installLabel = m_installing ? L"Kuruluyor..."
                : m_installedVersion.empty() ? L"✓   Kur ve Başlat"
                : (m_installedVersion == NOTBAS_VERSION_WSTR) ? L"↻   Yeniden Kur ve Başlat" : L"⬆   Yükselt ve Başlat";
            g.DrawString(installLabel, -1, &fBtn,
                Gdiplus::RectF(static_cast<float>(ri.left), static_cast<float>(ri.top), static_cast<float>(ri.right - ri.left), static_cast<float>(ri.bottom - ri.top)),
                &sfC, &whiteBr);

            FillRoundRect(g, static_cast<float>(rc.left), static_cast<float>(rc.top), static_cast<float>(rc.right - rc.left), static_cast<float>(rc.bottom - rc.top), 11,
                m_hoverId == 2 ? Gdiplus::Color(255, 51, 65, 95) : Gdiplus::Color(255, 30, 41, 66));
            g.DrawString(L"Kapat", -1, &fBtn,
                Gdiplus::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top), static_cast<float>(rc.right - rc.left), static_cast<float>(rc.bottom - rc.top)),
                &sfC, &whiteBr);
        }

        BitBlt(hdc, 0, 0, WND_W, WND_H, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, old);
        DeleteObject(hbmp);
        DeleteDC(mdc);
        EndPaint(m_hwnd, &ps);
    }

    HINSTANCE m_hInst = nullptr;
    HWND m_hwnd = nullptr;
    ULONG_PTR m_gdipToken = 0;
    HICON m_hIcon = nullptr;
    HICON m_hSmallIcon = nullptr;
    Gdiplus::Image* m_pLogoImg = nullptr;
    std::wstring m_detectedMic;
    std::wstring m_installedVersion;
    std::wstring m_statusText;
    float m_progress = 0.0f;
    int m_hoverId = 0;
    bool m_mkDesktop = true;
    bool m_mkStartMenu = true;
    bool m_autoMic = true;
    bool m_autostart = true;
    bool m_launchAfter = true;
    bool m_installing = false;
};

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        std::wstring cmd = argv[1];
        if (cmd == L"--verify-pack") {
            int rc = VerifyEmbeddedResources();
            LocalFree(argv);
            CoUninitialize();
            return rc;
        }
        if (cmd == L"--extract-to" && argc >= 3) {
            int rc = ExtractToDirectory(argv[2]);
            LocalFree(argv);
            CoUninitialize();
            return rc;
        }
        if (cmd == L"--test-locked-replace" && argc >= 3) {
            int rc = TestLockedReplace(argv[2]);
            LocalFree(argv);
            CoUninitialize();
            return rc;
        }
        if (cmd == L"--do-install") {
            bool mkD = (argc >= 3) ? (_wtoi(argv[2]) != 0) : true;
            bool mkS = (argc >= 4) ? (_wtoi(argv[3]) != 0) : true;
            bool auM = (argc >= 5) ? (_wtoi(argv[4]) != 0) : true;
            std::wstring err;
            int rc = PerformElevatedInstall(mkD, mkS, auM, err);
            LocalFree(argv);
            CoUninitialize();
            return rc;
        }
        if (cmd == L"--silent") {
            wchar_t selfPath[MAX_PATH]{};
            GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
            int rc = 0;
            if (IsUserAnAdmin()) {
                std::wstring err;
                rc = PerformElevatedInstall(true, true, true, err);
            } else {
                SHELLEXECUTEINFOW sei{ sizeof(sei) };
                sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOZONECHECKS;
                sei.lpVerb = L"runas";
                sei.lpFile = selfPath;
                sei.lpParameters = L"--do-install 1 1 1";
                sei.nShow = SW_HIDE;
                if (ShellExecuteExW(&sei) && sei.hProcess) {
                    WaitForSingleObject(sei.hProcess, 300000);
                    DWORD ec = 1;
                    GetExitCodeProcess(sei.hProcess, &ec);
                    rc = static_cast<int>(ec);
                    CloseHandle(sei.hProcess);
                } else {
                    rc = 1;
                }
            }
            if (rc == 0) {
                ConfigureUserAutostart(true);
                ShellExecuteW(nullptr, L"open", INST_EXE_PATH, nullptr, INSTALL_DIR, SW_SHOWNORMAL);
            }
            LocalFree(argv);
            CoUninitialize();
            return rc;
        }
        if (cmd == L"--uninstall") {
            const wchar_t* unTitle = L"notbas Kaldır";
            int ans = MessageBoxW(nullptr, L"notbas bilgisayarınızdan kaldırılsın mı?\nMikrofon ses ayarları orijinal haline geri yüklenecektir.", unTitle, MB_YESNO | MB_ICONQUESTION);
            if (ans == IDYES) {
                wchar_t selfPath[MAX_PATH]{};
                GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
                DWORD ec = 1;
                if (IsUserAnAdmin()) {
                    ec = static_cast<DWORD>(PerformElevatedUninstall());
                } else {
                    SHELLEXECUTEINFOW sei{ sizeof(sei) };
                    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOZONECHECKS;
                    sei.lpVerb = L"runas";
                    sei.lpFile = selfPath;
                    sei.lpParameters = L"--do-uninstall";
                    sei.nShow = SW_HIDE;
                    if (ShellExecuteExW(&sei) && sei.hProcess) {
                        WaitForSingleObject(sei.hProcess, 180000);
                        GetExitCodeProcess(sei.hProcess, &ec);
                        CloseHandle(sei.hProcess);
                    } else {
                        ec = 1223;  // UAC declined
                    }
                }
                if (ec == 0) {
                    ConfigureUserAutostart(false);
                    MessageBoxW(nullptr, L"notbas başarıyla kaldırıldı. Mikrofon ayarlarınız eski haline getirildi.", unTitle, MB_ICONINFORMATION);
                } else if (ec == 1223) {
                    MessageBoxW(nullptr, L"Yönetici izni verilmediği için notbas kaldırılmadı.", unTitle, MB_ICONWARNING);
                } else {
                    MessageBoxW(nullptr, (L"Kaldırma tamamlanamadı (Kod: " + std::to_wstring(ec) +
                                          L").\nAyrıntılar: C:\\ProgramData\\NotBas\\install_log.txt").c_str(), unTitle, MB_ICONERROR);
                }
            }
            LocalFree(argv);
            CoUninitialize();
            return 0;
        }
        if (cmd == L"--do-uninstall") {
            int rc = PerformElevatedUninstall();
            LocalFree(argv);
            CoUninitialize();
            return rc;
        }
    }
    if (argv) LocalFree(argv);

    // The browser tagged this file as "downloaded from the internet". SmartScreen has already been passed to get
    // here; drop the tag so the elevated relaunch of this same file is not stopped by a second zone check.
    {
        wchar_t selfPath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
        DeleteFileW((std::wstring(selfPath) + L":Zone.Identifier").c_str());
    }

    NotBasSetupWindow win;
    int rc = 1;
    if (win.Init(hInst)) {
        rc = win.Run();
    }
    CoUninitialize();
    return rc;
}
