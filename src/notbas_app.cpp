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
#include <objidl.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <sddl.h>
#include <aclapi.h>
#include <winsvc.h>
#include <tlhelp32.h>
#include <shlwapi.h>
#include <strsafe.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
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
#pragma comment(lib, "winhttp.lib")

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

static const wchar_t* APP_TITLE           = L"notbas v3";
static const wchar_t* RELEASES_URL        = L"https://github.com/notemov/notbas/releases/latest";

static const wchar_t* PKEY_FX_ASSOC_VAL   = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},0";
static const wchar_t* PKEY_FX_UI_CLSID    = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},3";
static const wchar_t* PKEY_FX_FRIENDLY    = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},4";
static const wchar_t* PKEY_FX_SFX_VAL     = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},5";
static const wchar_t* PKEY_FX_MFX_VAL     = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},6";
static const wchar_t* PKEY_FX_EFX_VAL     = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},7";
static const wchar_t* PKEY_COMP_SFX_VAL   = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},13";
static const wchar_t* PKEY_COMP_MFX_VAL   = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},14";
static const wchar_t* PKEY_COMP_EFX_VAL   = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},15";
static const wchar_t* PKEY_SFX_MODES_VAL  = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},5";
static const wchar_t* PKEY_MFX_MODES_VAL  = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},6";
static const wchar_t* PKEY_EFX_MODES_VAL  = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},7";
static const wchar_t* PKEY_DISABLE_SYSFX  = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
static const wchar_t* PKEY_FX_ITEM_DISP   = L"{b725f130-47ef-101a-a5f1-02608c9eebac},10";
static const wchar_t* KSNODETYPE_MIC_STR  = L"{DFF21BE1-F70F-11D0-B917-00A0C9223196}";

static const wchar_t* MODE_DEFAULT_STR    = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}";
static const wchar_t* MODE_COMM_STR       = L"{98951333-B9CD-48B1-A0A3-FF40682D73F7}";
static const wchar_t* MODE_SPEECH_STR     = L"{FC1CFC9B-B9D6-4CFA-B5E0-4BB2166878B2}";
static const wchar_t* MODE_RAW_STR        = L"{9E90EA20-B493-4FD1-A1A8-7E1361A956CF}";

static const wchar_t* REG_MM_CAPTURE_FMT  = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture\\%s\\FxProperties";
static const wchar_t* REG_MM_PROPS_FMT    = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture\\%s\\Properties";
static const wchar_t* REG_AUDIO_KEY       = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Audio";
static const wchar_t* WND_CLASS_NAME      = L"NotBasV2ModernWnd";

enum ChildIds {
    IDC_MIC_COMBO = 1001,
    IDC_PROFILE_COMBO,
    IDC_PROFILE_EDIT,
    IDM_TRAY_SHOW = 2001,
    IDM_TRAY_TOGGLE,
    IDM_TRAY_EXIT
};

static constexpr int HOTKEY_ID = 1;
static constexpr UINT_PTR TIMER_UI_ID = 100;
static constexpr UINT WM_NOTBAS_TRAY    = WM_APP + 101;
static constexpr UINT WM_NOTBAS_SHOW    = WM_APP + 102;
static constexpr UINT WM_NOTBAS_JOBDONE = WM_APP + 103;
static constexpr UINT WM_NOTBAS_UPDATE  = WM_APP + 104;
static constexpr UINT NOTBAS_TRAY_UID = 1;

struct MicDeviceInfo {
    std::wstring friendlyName;
    std::wstring endpointId;
    std::wstring guid;
    bool linked = false;
};

struct EffectProfile {
    std::wstring name;
    bool isBuiltin = false;
    float gain = 1.0f;
    float distortion = 1.0f;
    float clipping = 1.0f;
    bool limiter = false;
    float limiterThresh = 0.8f;
    bool delay = false;
    float delayTime = 0.3f;
    float delayFb = 0.5f;
    bool gate = false;
    float gateThresh = 0.005f;
    bool eq = false;
    bool bass = false;
    float bassDb = 0.0f;
    bool pitch = false;
    float pitchSemi = 0.0f;
    bool robot = false;
    float robotHz = 50.0f;
};

// Profile / live-state serialization: 17 '|' separated fields (v2 wrote the first 13).
static const wchar_t* PROFILE_FMT_OUT = L"%.3f|%.3f|%.3f|%d|%.3f|%d|%.3f|%.3f|%d|%.4f|%d|%d|%.3f|%d|%.2f|%d|%.1f";
static const wchar_t* PROFILE_FMT_IN  = L"%f|%f|%f|%d|%f|%d|%f|%f|%d|%f|%d|%d|%f|%d|%f|%d|%f";

std::wstring SerializeProfile(const EffectProfile& p) {
    wchar_t data[320];
    StringCchPrintfW(data, 320, PROFILE_FMT_OUT,
        p.gain, p.distortion, p.clipping, p.limiter ? 1 : 0, p.limiterThresh,
        p.delay ? 1 : 0, p.delayTime, p.delayFb, p.gate ? 1 : 0, p.gateThresh,
        p.eq ? 1 : 0, p.bass ? 1 : 0, p.bassDb,
        p.pitch ? 1 : 0, p.pitchSemi, p.robot ? 1 : 0, p.robotHz);
    return data;
}

bool ParseProfile(const wchar_t* data, EffectProfile& p) {
    int lim = 0, del = 0, gate = 0, eq = 0, bass = 0, pitch = 0, robot = 0;
    float semi = 0.0f, rhz = 50.0f;
    int n = swscanf_s(data, PROFILE_FMT_IN,
        &p.gain, &p.distortion, &p.clipping, &lim, &p.limiterThresh,
        &del, &p.delayTime, &p.delayFb, &gate, &p.gateThresh,
        &eq, &bass, &p.bassDb, &pitch, &semi, &robot, &rhz);
    if (n < 13) return false;
    p.limiter = (lim != 0);
    p.delay = (del != 0);
    p.gate = (gate != 0);
    p.eq = (eq != 0);
    p.bass = (bass != 0);
    if (n >= 17) {
        p.pitch = (pitch != 0);
        p.pitchSemi = (semi < NOTBAS_PITCH_MIN) ? NOTBAS_PITCH_MIN : (semi > NOTBAS_PITCH_MAX ? NOTBAS_PITCH_MAX : semi);
        p.robot = (robot != 0);
        p.robotHz = (rhz < NOTBAS_ROBOT_MIN) ? NOTBAS_ROBOT_MIN : (rhz > NOTBAS_ROBOT_MAX ? NOTBAS_ROBOT_MAX : rhz);
    }
    return true;
}

// ── Utility helpers ───────────────────────────────────────────────────────────

std::wstring GetExeDir() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s(path);
    size_t pos = s.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? s.substr(0, pos) : L".";
}

std::wstring GetIniPath() {
    wchar_t docs[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs))) {
        return std::wstring(docs) + L"\\notbas_settings.ini";
    }
    return GetExeDir() + L"\\notbas_settings.ini";
}

std::wstring GetOldNotModIniPath() {
    wchar_t docs[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs))) {
        return std::wstring(docs) + L"\\notmod_v2_native.ini";
    }
    return GetExeDir() + L"\\notmod_v2_native.ini";
}

void EnsureUtf16IniHeader(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        WORD bom = 0xFEFF;
        DWORD w = 0;
        WriteFile(h, &bom, sizeof(bom), &w, nullptr);
        CloseHandle(h);
    }
}

std::wstring ExtractGuidFromEndpointId(const std::wstring& id) {
    size_t lastDot = id.find_last_of(L'.');
    if (lastDot != std::wstring::npos && lastDot + 1 < id.size()) {
        std::wstring g = id.substr(lastDot + 1);
        if (!g.empty() && g.front() == L'{' && g.back() == L'}') return g;
    }
    return id;
}

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

std::vector<std::wstring> ParseMultiSz(const wchar_t* buf, DWORD byteLen) {
    std::vector<std::wstring> out;
    if (!buf || byteLen < sizeof(wchar_t)) return out;
    size_t chars = byteLen / sizeof(wchar_t);
    size_t i = 0;
    while (i < chars && buf[i] != L'\0') {
        std::wstring item(&buf[i]);
        i += item.size() + 1;
        out.push_back(item);
    }
    return out;
}

std::vector<wchar_t> BuildMultiSz(const std::vector<std::wstring>& items) {
    std::vector<wchar_t> buf;
    for (const auto& s : items) {
        buf.insert(buf.end(), s.begin(), s.end());
        buf.push_back(L'\0');
    }
    if (buf.empty()) buf.push_back(L'\0');
    buf.push_back(L'\0');
    return buf;
}

bool ContainsGuidInMultiSz(const std::vector<std::wstring>& list, const wchar_t* target) {
    for (const auto& item : list) {
        if (_wcsicmp(item.c_str(), target) == 0) return true;
    }
    return false;
}

bool ReadRegStringValue(HKEY hKey, const wchar_t* valName, std::wstring& outVal, DWORD& outType) {
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(hKey, valName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes == 0) return false;
    std::vector<BYTE> buf(bytes + 4, 0);
    if (RegQueryValueExW(hKey, valName, nullptr, &type, buf.data(), &bytes) != ERROR_SUCCESS) return false;
    outType = type;
    if (type == REG_SZ || type == REG_EXPAND_SZ) {
        outVal.assign(reinterpret_cast<const wchar_t*>(buf.data()));
        return true;
    } else if (type == REG_MULTI_SZ) {
        auto vec = ParseMultiSz(reinterpret_cast<const wchar_t*>(buf.data()), bytes);
        outVal.clear();
        for (size_t i = 0; i < vec.size(); ++i) {
            if (i > 0) outVal += L"|";
            outVal += vec[i];
        }
        return true;
    }
    return false;
}

bool CheckValHasClsid(HKEY hKey, const wchar_t* valName, const wchar_t* clsidStr) {
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(hKey, valName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes == 0) return false;
    std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, 0);
    if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &bytes) != ERROR_SUCCESS) return false;
    if (type == REG_SZ) return _wcsicmp(buf.data(), clsidStr) == 0;
    if (type == REG_MULTI_SZ) return ContainsGuidInMultiSz(ParseMultiSz(buf.data(), bytes), clsidStr);
    return false;
}

bool IsClsidLinkedOnGuid(const std::wstring& guid, const wchar_t* clsidStr) {
    wchar_t fxPath[256];
    StringCchPrintfW(fxPath, 256, REG_MM_CAPTURE_FMT, guid.c_str());

    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;

    bool found = CheckValHasClsid(hKey, PKEY_FX_SFX_VAL, clsidStr) ||
                 CheckValHasClsid(hKey, PKEY_COMP_SFX_VAL, clsidStr) ||
                 CheckValHasClsid(hKey, PKEY_FX_MFX_VAL, clsidStr) ||
                 CheckValHasClsid(hKey, PKEY_COMP_MFX_VAL, clsidStr) ||
                 CheckValHasClsid(hKey, PKEY_FX_EFX_VAL, clsidStr) ||
                 CheckValHasClsid(hKey, PKEY_COMP_EFX_VAL, clsidStr);
    RegCloseKey(hKey);
    return found;
}

std::vector<MicDeviceInfo> EnumerateActiveMicrophones() {
    std::vector<MicDeviceInfo> result;
    IMMDeviceEnumerator* pEnum = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pEnum))) || !pEnum) return result;

    IMMDeviceCollection* pCol = nullptr;
    if (SUCCEEDED(pEnum->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &pCol)) && pCol) {
        UINT count = 0;
        pCol->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* pDev = nullptr;
            if (SUCCEEDED(pCol->Item(i, &pDev)) && pDev) {
                MicDeviceInfo info;
                LPWSTR pId = nullptr;
                if (SUCCEEDED(pDev->GetId(&pId)) && pId) {
                    info.endpointId = pId;
                    info.guid = ExtractGuidFromEndpointId(info.endpointId);
                    CoTaskMemFree(pId);
                }
                IPropertyStore* pStore = nullptr;
                if (SUCCEEDED(pDev->OpenPropertyStore(STGM_READ, &pStore)) && pStore) {
                    PROPVARIANT var;
                    PropVariantInit(&var);
                    if (SUCCEEDED(pStore->GetValue(PKEY_Device_FriendlyName, &var)) && var.vt == VT_LPWSTR && var.pwszVal) {
                        info.friendlyName = var.pwszVal;
                    } else {
                        info.friendlyName = L"Mikrofon " + std::to_wstring(i + 1);
                    }
                    PropVariantClear(&var);
                    pStore->Release();
                }
                info.linked = IsClsidLinkedOnGuid(info.guid, NOTBAS_APO_CLSID_STR);
                result.push_back(info);
                pDev->Release();
            }
        }
        pCol->Release();
    }
    pEnum->Release();
    return result;
}

// Every capture endpoint Windows knows about (also unplugged / disabled ones), straight from the registry.
std::vector<std::wstring> EnumerateAllCaptureGuids() {
    std::vector<std::wstring> out;
    HKEY hCap = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture",
                      0, KEY_ENUMERATE_SUB_KEYS, &hCap) != ERROR_SUCCESS) {
        return out;
    }
    for (DWORD i = 0;; ++i) {
        wchar_t name[128];
        DWORD len = 128;
        LONG rc = RegEnumKeyExW(hCap, i, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc == ERROR_SUCCESS && name[0] == L'{') out.push_back(name);
    }
    RegCloseKey(hCap);
    return out;
}

bool IsNotBasLinkedAnywhere() {
    for (const auto& g : EnumerateAllCaptureGuids()) {
        if (IsClsidLinkedOnGuid(g, NOTBAS_APO_CLSID_STR)) return true;
    }
    return false;
}

// Plain read of the engine state file (works from any thread, no mapping kept open).
bool ReadStateSnapshot(NotBasSharedState& out) {
    HANDLE h = CreateFileW(NOTBAS_STATE_FILE, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD rd = 0;
    BOOL ok = ReadFile(h, &out, sizeof(out), &rd, nullptr);
    CloseHandle(h);
    return ok && rd == sizeof(out) && out.magic == NOTBAS_STATE_MAGIC;
}

// The elevated CLI reports back to the GUI through C:\ProgramData\NotBas\last_result.txt:
// line 1 = nonce chosen by the GUI, line 2 = exit code, rest = user-facing message.
void WriteResultFile(const std::wstring& nonce, int rc, const std::wstring& msg) {
    CreateDirectoryW(NOTBAS_DATA_DIR, nullptr);
    HANDLE h = CreateFileW(NOTBAS_RESULT_FILE, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::wstring body = std::wstring(1, static_cast<wchar_t>(0xFEFF)) + nonce + L"\n" + std::to_wstring(rc) + L"\n" + msg;
    DWORD w = 0;
    WriteFile(h, body.c_str(), static_cast<DWORD>(body.size() * sizeof(wchar_t)), &w, nullptr);
    CloseHandle(h);
}

bool ReadResultFile(const std::wstring& nonce, int& rc, std::wstring& msg) {
    HANDLE h = CreateFileW(NOTBAS_RESULT_FILE, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<wchar_t> buf(16384, 0);
    DWORD rd = 0;
    ReadFile(h, buf.data(), static_cast<DWORD>((buf.size() - 1) * sizeof(wchar_t)), &rd, nullptr);
    CloseHandle(h);
    std::wstring s(buf.data(), rd / sizeof(wchar_t));
    if (!s.empty() && s[0] == 0xFEFF) s.erase(0, 1);
    size_t p1 = s.find(L'\n');
    if (p1 == std::wstring::npos || s.substr(0, p1) != nonce) return false;
    size_t p2 = s.find(L'\n', p1 + 1);
    if (p2 == std::wstring::npos) return false;
    rc = _wtoi(s.substr(p1 + 1, p2 - p1 - 1).c_str());
    msg = s.substr(p2 + 1);
    return true;
}

// ── Security & Audio Engine Service Helpers (Elevated CLI) ────────────────────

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
        while (ss.dwCurrentState != SERVICE_STOPPED && (GetTickCount64() - t0) < 12000) {
            Sleep(150);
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

bool RestartAudioEngineCleanly(std::wstring& errMsg) {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
    if (!hScm) {
        errMsg = L"Windows ses servisi yöneticisi açılamadı.";
        return false;
    }

    std::vector<std::wstring> stoppedServices;
    StopServiceAndDependents(hScm, L"AudioEndpointBuilder", stoppedServices);
    TerminateLingeringAudiodg();

    auto startSvc = [&](const wchar_t* name) -> bool {
        SC_HANDLE hS = OpenServiceW(hScm, name, SERVICE_START | SERVICE_QUERY_STATUS);
        if (!hS) return false;
        SERVICE_STATUS ss{};
        StartServiceW(hS, 0, nullptr);
        ULONGLONG t0 = GetTickCount64();
        while (QueryServiceStatus(hS, &ss) && ss.dwCurrentState != SERVICE_RUNNING && (GetTickCount64() - t0) < 12000) {
            Sleep(150);
        }
        bool ok = (ss.dwCurrentState == SERVICE_RUNNING);
        CloseServiceHandle(hS);
        return ok;
    };

    bool okEndp = startSvc(L"AudioEndpointBuilder");
    bool okAudio = startSvc(L"Audiosrv");
    for (auto it = stoppedServices.rbegin(); it != stoppedServices.rend(); ++it) {
        if (_wcsicmp(it->c_str(), L"AudioEndpointBuilder") != 0 && _wcsicmp(it->c_str(), L"Audiosrv") != 0) {
            startSvc(it->c_str());
        }
    }

    CloseServiceHandle(hScm);
    if (!okEndp || !okAudio) {
        errMsg = L"Ses servisi tamamen yeniden başlatılamadı; gerekirse bilgisayarı yeniden başlatın.";
        return false;
    }
    Sleep(500);
    return true;
}

std::wstring GetBackupFilePath(const std::wstring& guid) {
    return std::wstring(NOTBAS_DATA_DIR) + L"\\backup_" + guid + L".ini";
}

std::wstring GetOldBackupFilePath(const std::wstring& guid) {
    return std::wstring(OLD_NOTMOD_DATA_DIR) + L"\\backup_" + guid + L".ini";
}

void BackupRegValue(HKEY hKey, const wchar_t* valName, const wchar_t* iniKey, const std::wstring& backupIni, bool onlyIfIniKeyMissing = false) {
    if (onlyIfIniKeyMissing) {
        wchar_t existing[64]{};
        if (GetPrivateProfileStringW(L"Backup", iniKey, L"", existing, 64, backupIni.c_str()) > 0) {
            return;
        }
    }
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(hKey, valName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS) {
        WritePrivateProfileStringW(L"Backup", iniKey, L"__MISSING__", backupIni.c_str());
        return;
    }
    std::wstring valStr;
    DWORD readType = 0;
    if (ReadRegStringValue(hKey, valName, valStr, readType)) {
        std::wstring encoded = (readType == REG_MULTI_SZ ? L"MULTI:" : L"SZ:") + valStr;
        WritePrivateProfileStringW(L"Backup", iniKey, encoded.c_str(), backupIni.c_str());
    }
}

void ResetDwordIfPresent(HKEY hKey, const wchar_t* valName, DWORD newVal) {
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(hKey, valName, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS && type == REG_DWORD) {
        RegSetValueExW(hKey, valName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&newVal), sizeof(newVal));
    }
}

void RestoreRegValue(HKEY hKey, const wchar_t* valName, const wchar_t* iniKey, const std::wstring& backupIni) {
    wchar_t buf[2048]{};
    GetPrivateProfileStringW(L"Backup", iniKey, L"", buf, 2048, backupIni.c_str());
    std::wstring s(buf);
    if (s.empty()) return;

    if (s == L"__MISSING__") {
        RegDeleteValueW(hKey, valName);
        return;
    }
    if (s.rfind(L"SZ:", 0) == 0) {
        std::wstring v = s.substr(3);
        RegSetValueExW(hKey, valName, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    } else if (s.rfind(L"MULTI:", 0) == 0) {
        std::wstring rest = s.substr(6);
        std::vector<std::wstring> items;
        size_t start = 0;
        while (start < rest.size()) {
            size_t pos = rest.find(L'|', start);
            if (pos == std::wstring::npos) {
                items.push_back(rest.substr(start));
                break;
            }
            items.push_back(rest.substr(start, pos - start));
            start = pos + 1;
        }
        auto msz = BuildMultiSz(items);
        RegSetValueExW(hKey, valName, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(msz.data()), static_cast<DWORD>(msz.size() * sizeof(wchar_t)));
    }
}

void RemoveClsidFromValues(HKEY hFx, const wchar_t* singleVal, const wchar_t* compVal, const wchar_t* clsidStr) {
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(hFx, singleVal, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS) {
        std::wstring v; DWORD rt = 0;
        if (ReadRegStringValue(hFx, singleVal, v, rt) && EqualsIgnoreCase(v, clsidStr)) {
            RegDeleteValueW(hFx, singleVal);
        }
    }
    if (RegQueryValueExW(hFx, compVal, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS && bytes > 0 && type == REG_MULTI_SZ) {
        std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, 0);
        RegQueryValueExW(hFx, compVal, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &bytes);
        auto list = ParseMultiSz(buf.data(), bytes);
        std::vector<std::wstring> filtered;
        for (const auto& s : list) {
            if (!EqualsIgnoreCase(s, clsidStr)) filtered.push_back(s);
        }
        if (filtered.empty()) RegDeleteValueW(hFx, compVal);
        else {
            auto msz = BuildMultiSz(filtered);
            RegSetValueExW(hFx, compVal, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(msz.data()), static_cast<DWORD>(msz.size() * sizeof(wchar_t)));
        }
    }
}

void AttachClsidToSlot(HKEY hFx, const wchar_t* singleVal, const wchar_t* compVal, const wchar_t* modesVal, bool useCompositeOnlyIfPresent, bool includeRawMode) {
    DWORD type = 0, bytes = 0;
    if (useCompositeOnlyIfPresent && RegQueryValueExW(hFx, compVal, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS && bytes > 0 && type == REG_MULTI_SZ) {
        std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, 0);
        RegQueryValueExW(hFx, compVal, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &bytes);
        auto list = ParseMultiSz(buf.data(), bytes);
        if (!ContainsGuidInMultiSz(list, NOTBAS_APO_CLSID_STR)) {
            list.push_back(NOTBAS_APO_CLSID_STR);
            auto msz = BuildMultiSz(list);
            RegSetValueExW(hFx, compVal, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(msz.data()), static_cast<DWORD>(msz.size() * sizeof(wchar_t)));
        }
    } else {
        RegSetValueExW(hFx, singleVal, 0, REG_SZ, reinterpret_cast<const BYTE*>(NOTBAS_APO_CLSID_STR), static_cast<DWORD>((wcslen(NOTBAS_APO_CLSID_STR) + 1) * sizeof(wchar_t)));
    }

    std::vector<std::wstring> modes;
    if (RegQueryValueExW(hFx, modesVal, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS && bytes > 0 && type == REG_MULTI_SZ) {
        std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, 0);
        RegQueryValueExW(hFx, modesVal, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &bytes);
        modes = ParseMultiSz(buf.data(), bytes);
    }
    if (!ContainsGuidInMultiSz(modes, MODE_DEFAULT_STR)) modes.push_back(MODE_DEFAULT_STR);
    if (!ContainsGuidInMultiSz(modes, MODE_COMM_STR))    modes.push_back(MODE_COMM_STR);
    if (!ContainsGuidInMultiSz(modes, MODE_SPEECH_STR))  modes.push_back(MODE_SPEECH_STR);
    if (includeRawMode && !ContainsGuidInMultiSz(modes, MODE_RAW_STR)) modes.push_back(MODE_RAW_STR);
    auto modesMsz = BuildMultiSz(modes);
    RegSetValueExW(hFx, modesVal, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(modesMsz.data()), static_cast<DWORD>(modesMsz.size() * sizeof(wchar_t)));
}

void ProbeEngineOnGuid(const std::wstring& guid, bool& outNormalOk, bool& outRawOk, HRESULT& outLastHr) {
    outNormalOk = false;
    outRawOk = false;
    outLastHr = S_OK;

    std::wstring targetEp;
    auto mics = EnumerateActiveMicrophones();
    for (const auto& m : mics) {
        if (EqualsIgnoreCase(m.guid, guid)) {
            targetEp = m.endpointId;
            break;
        }
    }
    if (targetEp.empty()) return;

    IMMDeviceEnumerator* pEnum = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pEnum))) || !pEnum) return;

    auto testMode = [&](bool rawMode, bool& okFlag) {
        for (int attempt = 0; attempt < 3 && !okFlag; ++attempt) {
            if (attempt > 0) Sleep(300);
            IMMDevice* pDev = nullptr;
            if (SUCCEEDED(pEnum->GetDevice(targetEp.c_str(), &pDev)) && pDev) {
                IAudioClient2* pClient2 = nullptr;
                outLastHr = pDev->Activate(__uuidof(IAudioClient2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&pClient2));
                if (SUCCEEDED(outLastHr) && pClient2) {
                    AudioClientProperties props{};
                    props.cbSize = sizeof(props);
                    props.eCategory = AudioCategory_Communications;
                    props.Options = rawMode ? AUDCLNT_STREAMOPTIONS_RAW : AUDCLNT_STREAMOPTIONS_NONE;
                    pClient2->SetClientProperties(&props);

                    WAVEFORMATEX* pwfx = nullptr;
                    outLastHr = pClient2->GetMixFormat(&pwfx);
                    if (SUCCEEDED(outLastHr) && pwfx) {
                        outLastHr = pClient2->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, pwfx, nullptr);
                        if (SUCCEEDED(outLastHr)) {
                            // IAudioEffectsManager only exists on Windows 11 22H2+. On Windows 10 (and with some
                            // drivers) the engine's own heartbeat is the proof that audio flows through notbas.
                            // Other apps may already stream through notbas on another mic, so compare against a
                            // baseline taken over the same interval without our stream.
                            NotBasSharedState b0{}, b1{}, before{};
                            LONGLONG baseline = 0;
                            if (ReadStateSnapshot(b0)) {
                                Sleep(260);
                                if (ReadStateSnapshot(b1)) baseline = b1.apo_heartbeat - b0.apo_heartbeat;
                            }
                            const bool haveBefore = ReadStateSnapshot(before);
                            IAudioEffectsManager* pMgr = nullptr;
                            if (SUCCEEDED(pClient2->GetService(__uuidof(IAudioEffectsManager), reinterpret_cast<void**>(&pMgr))) && pMgr) {
                                AUDIO_EFFECT* pFx = nullptr;
                                UINT32 numFx = 0;
                                if (SUCCEEDED(pMgr->GetAudioEffects(&pFx, &numFx)) && pFx) {
                                    for (UINT32 k = 0; k < numFx; ++k) {
                                        if (IsEqualGUID(pFx[k].id, CLSID_NotBasAPO)) okFlag = true;
                                    }
                                    CoTaskMemFree(pFx);
                                }
                                pMgr->Release();
                            }
                            pClient2->Start();
                            Sleep(260);
                            pClient2->Stop();
                            NotBasSharedState after{};
                            if (!okFlag && haveBefore && ReadStateSnapshot(after) &&
                                (after.apo_heartbeat - before.apo_heartbeat) > baseline + 8) {
                                okFlag = true;
                            }
                        }
                        CoTaskMemFree(pwfx);
                    }
                    pClient2->Release();
                }
                pDev->Release();
            }
        }
    };

    testMode(false, outNormalOk);
    testMode(true, outRawOk);
    pEnum->Release();
}

void CleanupOldNotModIfUnused() {
    auto mics = EnumerateActiveMicrophones();
    for (const auto& m : mics) {
        if (IsClsidLinkedOnGuid(m.guid, OLD_NOTMOD_CLSID_STR)) return;
    }
    wchar_t k1[256], k2[256];
    StringCchPrintfW(k1, 256, L"SOFTWARE\\Classes\\CLSID\\%s", OLD_NOTMOD_CLSID_STR);
    StringCchPrintfW(k2, 256, L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\%s", OLD_NOTMOD_CLSID_STR);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, k1);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, k2);
}

// Stage 1 (once per run): engine DLL in place, ACLs, state file, COM/APO registration, audiodg policy.
int PrepareEngineInstall(std::wstring& outMsg, bool& dgChanged) {
    dgChanged = false;
    std::wstring srcDll = GetExeDir() + L"\\notbas_apo.dll";
    if (GetFileAttributesW(srcDll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        outMsg = L"notbas ses motoru dosyası bulunamadı:\n" + srcDll;
        return 2;
    }

    CreateDirectoryW(NOTBAS_PROGRAM_DIR, nullptr);
    if (!EqualsIgnoreCase(srcDll, NOTBAS_APO_DEST_DLL)) {
        if (!CopyFileW(srcDll.c_str(), NOTBAS_APO_DEST_DLL, FALSE)) {
            DWORD err = GetLastError();
            if (err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED || err == ERROR_USER_MAPPED_FILE) {
                std::wstring tmpErr;
                SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
                std::vector<std::wstring> stopped;
                if (hScm) {
                    StopServiceAndDependents(hScm, L"AudioEndpointBuilder", stopped);
                    CloseServiceHandle(hScm);
                }
                TerminateLingeringAudiodg();
                std::wstring oldDll = std::wstring(NOTBAS_APO_DEST_DLL) + L".old";
                DeleteFileW(oldDll.c_str());
                if (!CopyFileW(srcDll.c_str(), NOTBAS_APO_DEST_DLL, FALSE)) {
                    if (MoveFileExW(NOTBAS_APO_DEST_DLL, oldDll.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                        MoveFileExW(oldDll.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
                    }
                    if (!CopyFileW(srcDll.c_str(), NOTBAS_APO_DEST_DLL, FALSE)) {
                        outMsg = L"notbas ses motoru kopyalanamadı (Hata: " + std::to_wstring(GetLastError()) + L").";
                        return 3;
                    }
                }
            } else {
                outMsg = L"notbas ses motoru kopyalanamadı (Hata: " + std::to_wstring(err) + L").";
                return 3;
            }
        }
    }

    ApplySddlToPath(NOTBAS_PROGRAM_DIR, L"D:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICI;GRGX;;;LS)(A;OICI;GRGX;;;BU)(A;OICI;GRGX;;;AC)(A;OICI;GRGX;;;S-1-15-2-2)");
    ApplySddlToPath(NOTBAS_APO_DEST_DLL, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGX;;;LS)(A;;GRGX;;;BU)(A;;GRGX;;;AC)(A;;GRGX;;;S-1-15-2-2)");

    CreateDirectoryW(NOTBAS_DATA_DIR, nullptr);
    ApplySddlToPath(NOTBAS_DATA_DIR, L"D:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICI;GRGWGX;;;LS)(A;OICI;GRGWGX;;;BU)(A;OICI;GRGWGX;;;AC)(A;OICI;GRGWGX;;;S-1-15-2-2)");

    HANDLE hFile = CreateFileW(NOTBAS_STATE_FILE, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        outMsg = L"Durum dosyası oluşturulamadı.";
        return 4;
    }
    LARGE_INTEGER sz{};
    GetFileSizeEx(hFile, &sz);
    if (sz.QuadPart < static_cast<LONGLONG>(sizeof(NotBasSharedState))) {
        NotBasSharedState init{};
        InitDefaultNotBasState(&init);
        DWORD written = 0;
        WriteFile(hFile, &init, sizeof(init), &written, nullptr);
        BYTE pad[4096]{};
        if (sizeof(init) < 4096) WriteFile(hFile, pad, 4096 - sizeof(init), &written, nullptr);
    }
    CloseHandle(hFile);
    ApplySddlToPath(NOTBAS_STATE_FILE, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGWGX;;;LS)(A;;GRGWGX;;;BU)(A;;GRGWGX;;;AC)(A;;GRGWGX;;;S-1-15-2-2)");

    HMODULE hDll = LoadLibraryW(NOTBAS_APO_DEST_DLL);
    if (!hDll) {
        outMsg = L"notbas ses motoru yüklenemedi (Hata: " + std::to_wstring(GetLastError()) + L").";
        return 5;
    }
    using FnReg = HRESULT(STDAPICALLTYPE*)();
    FnReg pReg = reinterpret_cast<FnReg>(GetProcAddress(hDll, "DllRegisterServer"));
    HRESULT hr = pReg ? pReg() : E_FAIL;
    FreeLibrary(hDll);
    if (FAILED(hr)) {
        outMsg = L"notbas ses motoru kaydı başarısız (Kod: " + std::to_wstring(hr) + L").";
        return 6;
    }

    HKEY hAudioKey = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, REG_AUDIO_KEY, 0, nullptr, 0, KEY_READ | KEY_SET_VALUE, nullptr, &hAudioKey, nullptr) == ERROR_SUCCESS) {
        DWORD prev = 0, psz = sizeof(prev), pt = 0;
        const bool hadValue = (RegQueryValueExW(hAudioKey, L"DisableProtectedAudioDG", nullptr, &pt, reinterpret_cast<BYTE*>(&prev), &psz) == ERROR_SUCCESS && pt == REG_DWORD);
        if (!hadValue || prev != 1) {
            dgChanged = true;
        }
        // Remember the original system value once, so a full uninstall can put Windows back exactly as it was.
        wchar_t existing[32]{};
        if (GetPrivateProfileStringW(L"System", L"DisableProtectedAudioDG", L"", existing, 32, NOTBAS_SYSBACKUP_INI) == 0) {
            std::wstring v = hadValue ? std::to_wstring(prev) : std::wstring(L"__MISSING__");
            WritePrivateProfileStringW(L"System", L"DisableProtectedAudioDG", v.c_str(), NOTBAS_SYSBACKUP_INI);
        }
        DWORD one = 1;
        RegSetValueExW(hAudioKey, L"DisableProtectedAudioDG", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one));
        RegCloseKey(hAudioKey);
    }
    NotBasLog(L"engine prepared (dll registered, audiodg policy " + std::wstring(dgChanged ? L"changed" : L"unchanged") + L")");
    return 0;
}

void ClearDeviceFailCounters(const std::wstring& guid) {
    DWORD zero = 0;
    wchar_t propsPath[256];
    StringCchPrintfW(propsPath, 256, REG_MM_PROPS_FMT, guid.c_str());
    HKEY hProps = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, propsPath, 0, KEY_READ | KEY_SET_VALUE, &hProps) == ERROR_SUCCESS) {
        RegSetValueExW(hProps, PKEY_DISABLE_SYSFX, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
        for (int idx : { 8, 9, 31, 32, 33, 34, 35 }) {
            ResetDwordIfPresent(hProps, (L"{b3f8fa53-0004-438e-9003-51a46e139bfc}," + std::to_wstring(idx)).c_str(), 0);
        }
        RegCloseKey(hProps);
    }
}

// Second chance for drivers that ignore endpoint effects: move notbas from the EFX slot to the SFX slot.
void FallbackGuidToSfx(const std::wstring& guid, bool hasCompSfx) {
    wchar_t fxPath[256];
    StringCchPrintfW(fxPath, 256, REG_MM_CAPTURE_FMT, guid.c_str());
    std::wstring backupIni = GetBackupFilePath(guid);
    HKEY hFx = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath, 0, KEY_READ | KEY_SET_VALUE, &hFx) == ERROR_SUCCESS) {
        DWORD zero = 0;
        RestoreRegValue(hFx, PKEY_FX_EFX_VAL, L"EfxSingle", backupIni);
        RestoreRegValue(hFx, PKEY_COMP_EFX_VAL, L"EfxComp", backupIni);
        RestoreRegValue(hFx, PKEY_EFX_MODES_VAL, L"EfxModes", backupIni);
        AttachClsidToSlot(hFx, PKEY_FX_SFX_VAL, PKEY_COMP_SFX_VAL, PKEY_SFX_MODES_VAL, hasCompSfx, false);
        RegSetValueExW(hFx, PKEY_DISABLE_SYSFX, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
        RegCloseKey(hFx);
    }
    ClearDeviceFailCounters(guid);
    NotBasLog(L"  " + guid + L": endpoint effect not picked up, switched to SFX slot");
}

// Stage 2 (per mic, no audio restart): attach notbas as endpoint effect (EFX + RAW), backing up the original slots.
int LinkGuidRegistry(const std::wstring& guid, std::wstring& outMsg, bool& hasCompSfx) {
    hasCompSfx = false;
    wchar_t fxPath[256];
    StringCchPrintfW(fxPath, 256, REG_MM_CAPTURE_FMT, guid.c_str());
    HKEY hFx = nullptr;
    LONG rerr = RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath, 0, KEY_READ | KEY_SET_VALUE, &hFx);
    if (rerr != ERROR_SUCCESS) {
        rerr = RegCreateKeyExW(HKEY_LOCAL_MACHINE, fxPath, 0, nullptr, 0, KEY_READ | KEY_SET_VALUE, nullptr, &hFx, nullptr);
    }
    if (rerr != ERROR_SUCCESS) {
        outMsg = L"Mikrofon ses efekti ayarlarına erişilemedi (Kod: " + std::to_wstring(rerr) + L").";
        NotBasLog(L"  " + guid + L": FxProperties open/create failed, error " + std::to_wstring(rerr));
        return 7;
    }

    std::wstring backupIni = GetBackupFilePath(guid);
    std::wstring oldBackup = GetOldBackupFilePath(guid);
    if (GetFileAttributesW(backupIni.c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(oldBackup.c_str()) != INVALID_FILE_ATTRIBUTES) {
        CopyFileW(oldBackup.c_str(), backupIni.c_str(), FALSE);
    }

    // If previous NotMod CLSID was attached on this endpoint, strip it cleanly and restore original slot first
    if (IsClsidLinkedOnGuid(guid, OLD_NOTMOD_CLSID_STR)) {
        if (GetFileAttributesW(backupIni.c_str()) != INVALID_FILE_ATTRIBUTES) {
            RestoreRegValue(hFx, PKEY_FX_ASSOC_VAL, L"Assoc", backupIni);
            RestoreRegValue(hFx, PKEY_FX_FRIENDLY, L"Friendly", backupIni);
            RestoreRegValue(hFx, PKEY_FX_ITEM_DISP, L"ItemDisplay", backupIni);
            RestoreRegValue(hFx, PKEY_FX_UI_CLSID, L"UiClsid", backupIni);
            RestoreRegValue(hFx, PKEY_FX_SFX_VAL, L"SfxSingle", backupIni);
            RestoreRegValue(hFx, PKEY_COMP_SFX_VAL, L"SfxComp", backupIni);
            RestoreRegValue(hFx, PKEY_SFX_MODES_VAL, L"SfxModes", backupIni);
            RestoreRegValue(hFx, PKEY_FX_EFX_VAL, L"EfxSingle", backupIni);
            RestoreRegValue(hFx, PKEY_COMP_EFX_VAL, L"EfxComp", backupIni);
            RestoreRegValue(hFx, PKEY_EFX_MODES_VAL, L"EfxModes", backupIni);
        } else {
            RemoveClsidFromValues(hFx, PKEY_FX_SFX_VAL, PKEY_COMP_SFX_VAL, OLD_NOTMOD_CLSID_STR);
            RemoveClsidFromValues(hFx, PKEY_FX_MFX_VAL, PKEY_COMP_MFX_VAL, OLD_NOTMOD_CLSID_STR);
            RemoveClsidFromValues(hFx, PKEY_FX_EFX_VAL, PKEY_COMP_EFX_VAL, OLD_NOTMOD_CLSID_STR);
        }
    }

    bool hadBackup = (GetFileAttributesW(backupIni.c_str()) != INVALID_FILE_ATTRIBUTES);
    if (!hadBackup) {
        BackupRegValue(hFx, PKEY_FX_ASSOC_VAL, L"Assoc", backupIni);
        BackupRegValue(hFx, PKEY_FX_FRIENDLY, L"Friendly", backupIni);
        BackupRegValue(hFx, PKEY_FX_SFX_VAL, L"SfxSingle", backupIni);
        BackupRegValue(hFx, PKEY_COMP_SFX_VAL, L"SfxComp", backupIni);
        BackupRegValue(hFx, PKEY_SFX_MODES_VAL, L"SfxModes", backupIni);
        BackupRegValue(hFx, PKEY_FX_EFX_VAL, L"EfxSingle", backupIni);
        BackupRegValue(hFx, PKEY_COMP_EFX_VAL, L"EfxComp", backupIni);
        BackupRegValue(hFx, PKEY_EFX_MODES_VAL, L"EfxModes", backupIni);
    }
    BackupRegValue(hFx, PKEY_FX_ITEM_DISP, L"ItemDisplay", backupIni, true);
    BackupRegValue(hFx, PKEY_FX_UI_CLSID, L"UiClsid", backupIni, true);

    DWORD t = 0, b = 0;
    bool hasCompEfx = (RegQueryValueExW(hFx, PKEY_COMP_EFX_VAL, nullptr, &t, nullptr, &b) == ERROR_SUCCESS && b > 0);
    hasCompSfx = (RegQueryValueExW(hFx, PKEY_COMP_SFX_VAL, nullptr, &t, nullptr, &b) == ERROR_SUCCESS && b > 0);

    // Phase 1: Try Endpoint Effects (EFX + MODE_RAW) first so RAW capture streams can also pass through
    AttachClsidToSlot(hFx, PKEY_FX_EFX_VAL, PKEY_COMP_EFX_VAL, PKEY_EFX_MODES_VAL, hasCompEfx, true);

    const wchar_t* friendly = L"notbas Ses Motoru";
    RegSetValueExW(hFx, PKEY_FX_FRIENDLY, 0, REG_SZ, reinterpret_cast<const BYTE*>(friendly), static_cast<DWORD>((wcslen(friendly) + 1) * sizeof(wchar_t)));
    RegSetValueExW(hFx, PKEY_FX_ITEM_DISP, 0, REG_SZ, reinterpret_cast<const BYTE*>(friendly), static_cast<DWORD>((wcslen(friendly) + 1) * sizeof(wchar_t)));
    RegDeleteValueW(hFx, PKEY_FX_UI_CLSID);

    DWORD zero = 0;
    RegSetValueExW(hFx, PKEY_DISABLE_SYSFX, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
    if (RegQueryValueExW(hFx, PKEY_FX_ASSOC_VAL, nullptr, &t, nullptr, &b) != ERROR_SUCCESS) {
        RegSetValueExW(hFx, PKEY_FX_ASSOC_VAL, 0, REG_SZ, reinterpret_cast<const BYTE*>(KSNODETYPE_MIC_STR), static_cast<DWORD>((wcslen(KSNODETYPE_MIC_STR) + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(hFx);
    ClearDeviceFailCounters(guid);
    NotBasLog(L"  " + guid + L": linked as endpoint effect");
    return 0;
}

int RunInstallCli(const std::wstring& guid, std::wstring& outMsg) {
    if (guid.empty()) {
        outMsg = L"Geçersiz mikrofon kimliği.";
        return 1;
    }
    NotBasLog(L"--install-guid " + guid + L" (" + NotBasWindowsVersion() + L")");
    bool dgChanged = false;
    int rc = PrepareEngineInstall(outMsg, dgChanged);
    if (rc != 0) { NotBasLog(L"prepare failed rc=" + std::to_wstring(rc) + L": " + outMsg); return rc; }
    bool hasCompSfx = false;
    rc = LinkGuidRegistry(guid, outMsg, hasCompSfx);
    if (rc != 0) return rc;
    CleanupOldNotModIfUnused();

    std::wstring svcErr;
    RestartAudioEngineCleanly(svcErr);

    bool normalOk = false, rawOk = false;
    HRESULT probeHr = S_OK;
    ProbeEngineOnGuid(guid, normalOk, rawOk, probeHr);

    // Fallback to SFX within the same elevated call if this USB/hardware driver ignored EFX
    if (!normalOk && !rawOk && probeHr != AUDCLNT_E_DEVICE_IN_USE) {
        FallbackGuidToSfx(guid, hasCompSfx);
        RestartAudioEngineCleanly(svcErr);
        ProbeEngineOnGuid(guid, normalOk, rawOk, probeHr);
    }
    NotBasLog(L"  probe: normal=" + std::to_wstring(normalOk) + L" raw=" + std::to_wstring(rawOk) + L" hr=0x" +
              [&] { wchar_t b[16]; swprintf_s(b, L"%08X", static_cast<unsigned>(probeHr)); return std::wstring(b); }());

    outMsg = L"notbas ses motoru seçili mikrofona bağlandı!";
    if (rawOk) {
        outMsg += L"\n(Tam Mod / RAW akış desteği de aktif.)";
    }
    if (dgChanged) {
        outMsg += L"\n\nNot: İlk kurulumda Windows ses koruması güncellendi; efektler hemen gelmezse bilgisayarı 1 kez yeniden başlatın.";
    }
    if (!svcErr.empty()) outMsg += L"\n" + svcErr;
    return 0;
}

// Installer path: link notbas to EVERY active microphone in one pass (one audio-service restart, then a
// verification per mic, SFX fallback only where needed), so whatever mic the user picks in Discord/OBS/a game
// already carries the effects. Exit code: 0 = at least one mic verified or linked, 8 = no microphone, else failure.
int RunInstallAllCli(std::wstring& outMsg) {
    NotBasLog(L"--install-all (" + NotBasWindowsVersion() + L", notbas " NOTBAS_VERSION_WSTR L")");
    bool dgChanged = false;
    int rc = PrepareEngineInstall(outMsg, dgChanged);
    if (rc != 0) { NotBasLog(L"prepare failed rc=" + std::to_wstring(rc) + L": " + outMsg); return rc; }

    auto mics = EnumerateActiveMicrophones();
    NotBasLog(L"active microphones: " + std::to_wstring(mics.size()));
    if (mics.empty()) {
        outMsg = L"Aktif mikrofon bulunamadı. Mikrofonu takıp notbas içinden 'Mikrofona Bağla' diyebilirsiniz.";
        return 8;
    }

    struct Item { std::wstring guid, name; bool linked = false, compSfx = false, ok = false, raw = false; HRESULT hr = S_OK; };
    std::vector<Item> items;
    for (const auto& m : mics) {
        Item it;
        it.guid = m.guid;
        it.name = m.friendlyName;
        std::wstring err;
        NotBasLog(L"linking " + m.friendlyName + L" " + m.guid);
        it.linked = (LinkGuidRegistry(m.guid, err, it.compSfx) == 0);
        items.push_back(it);
    }
    CleanupOldNotModIfUnused();

    std::wstring svcErr;
    RestartAudioEngineCleanly(svcErr);
    if (!svcErr.empty()) NotBasLog(L"audio restart: " + svcErr);

    bool anyFallback = false;
    for (auto& it : items) {
        if (!it.linked) continue;
        ProbeEngineOnGuid(it.guid, it.ok, it.raw, it.hr);
        if (!it.ok && !it.raw && it.hr != AUDCLNT_E_DEVICE_IN_USE) {
            FallbackGuidToSfx(it.guid, it.compSfx);
            anyFallback = true;
        }
    }
    if (anyFallback) {
        RestartAudioEngineCleanly(svcErr);
        for (auto& it : items) {
            if (it.linked && !it.ok && !it.raw && it.hr != AUDCLNT_E_DEVICE_IN_USE) ProbeEngineOnGuid(it.guid, it.ok, it.raw, it.hr);
        }
    }

    int linkedCount = 0, verified = 0;
    outMsg.clear();
    for (const auto& it : items) {
        if (it.linked) ++linkedCount;
        if (it.ok || it.raw) ++verified;
        wchar_t hrBuf[16];
        swprintf_s(hrBuf, L"%08X", static_cast<unsigned>(it.hr));
        NotBasLog(L"  result " + it.name + L": linked=" + std::to_wstring(it.linked) + L" verified=" + std::to_wstring(it.ok || it.raw) +
                  L" raw=" + std::to_wstring(it.raw) + L" hr=0x" + hrBuf);
        outMsg += (it.ok || it.raw ? L"✓ " : (it.linked ? L"• " : L"✗ ")) + it.name + L"\n";
    }
    NotBasLog(L"install-all done: linked " + std::to_wstring(linkedCount) + L"/" + std::to_wstring(items.size()) +
              L", verified " + std::to_wstring(verified));
    return linkedCount > 0 ? 0 : 7;
}

// Removes notbas (and the legacy NotMod CLSID) from one endpoint, restoring the backed-up FX slots.
// Does not restart the audio service.
void UnlinkGuid(const std::wstring& guid) {
    wchar_t fxPath[256];
    StringCchPrintfW(fxPath, 256, REG_MM_CAPTURE_FMT, guid.c_str());

    HKEY hFx = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath, 0, KEY_READ | KEY_SET_VALUE, &hFx) == ERROR_SUCCESS) {
        std::wstring backupIni = GetBackupFilePath(guid);
        if (GetFileAttributesW(backupIni.c_str()) != INVALID_FILE_ATTRIBUTES) {
            RestoreRegValue(hFx, PKEY_FX_ASSOC_VAL, L"Assoc", backupIni);
            RestoreRegValue(hFx, PKEY_FX_FRIENDLY, L"Friendly", backupIni);
            RestoreRegValue(hFx, PKEY_FX_ITEM_DISP, L"ItemDisplay", backupIni);
            RestoreRegValue(hFx, PKEY_FX_UI_CLSID, L"UiClsid", backupIni);
            RestoreRegValue(hFx, PKEY_FX_SFX_VAL, L"SfxSingle", backupIni);
            RestoreRegValue(hFx, PKEY_COMP_SFX_VAL, L"SfxComp", backupIni);
            RestoreRegValue(hFx, PKEY_SFX_MODES_VAL, L"SfxModes", backupIni);
            RestoreRegValue(hFx, PKEY_FX_EFX_VAL, L"EfxSingle", backupIni);
            RestoreRegValue(hFx, PKEY_COMP_EFX_VAL, L"EfxComp", backupIni);
            RestoreRegValue(hFx, PKEY_EFX_MODES_VAL, L"EfxModes", backupIni);
            DeleteFileW(backupIni.c_str());
        } else {
            RemoveClsidFromValues(hFx, PKEY_FX_SFX_VAL, PKEY_COMP_SFX_VAL, NOTBAS_APO_CLSID_STR);
            RemoveClsidFromValues(hFx, PKEY_FX_MFX_VAL, PKEY_COMP_MFX_VAL, NOTBAS_APO_CLSID_STR);
            RemoveClsidFromValues(hFx, PKEY_FX_EFX_VAL, PKEY_COMP_EFX_VAL, NOTBAS_APO_CLSID_STR);
            RemoveClsidFromValues(hFx, PKEY_FX_SFX_VAL, PKEY_COMP_SFX_VAL, OLD_NOTMOD_CLSID_STR);
            RemoveClsidFromValues(hFx, PKEY_FX_MFX_VAL, PKEY_COMP_MFX_VAL, OLD_NOTMOD_CLSID_STR);
            RemoveClsidFromValues(hFx, PKEY_FX_EFX_VAL, PKEY_COMP_EFX_VAL, OLD_NOTMOD_CLSID_STR);
        }
        RegCloseKey(hFx);
    }
}

void UnregisterEngineDll() {
    if (GetFileAttributesW(NOTBAS_APO_DEST_DLL) == INVALID_FILE_ATTRIBUTES) return;
    HMODULE hDll = LoadLibraryW(NOTBAS_APO_DEST_DLL);
    if (hDll) {
        using FnUnreg = HRESULT(STDAPICALLTYPE*)();
        FnUnreg pUnreg = reinterpret_cast<FnUnreg>(GetProcAddress(hDll, "DllUnregisterServer"));
        if (pUnreg) pUnreg();
        FreeLibrary(hDll);
    }
}

// Puts HKLM\...\Audio\DisableProtectedAudioDG back to the value recorded before notbas changed it.
void RestoreSystemAudioSettings() {
    wchar_t v[32]{};
    if (GetPrivateProfileStringW(L"System", L"DisableProtectedAudioDG", L"", v, 32, NOTBAS_SYSBACKUP_INI) == 0) return;
    HKEY hAudioKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, REG_AUDIO_KEY, 0, KEY_SET_VALUE, &hAudioKey) == ERROR_SUCCESS) {
        if (wcscmp(v, L"__MISSING__") == 0) {
            RegDeleteValueW(hAudioKey, L"DisableProtectedAudioDG");
        } else {
            DWORD d = static_cast<DWORD>(_wtoi(v));
            RegSetValueExW(hAudioKey, L"DisableProtectedAudioDG", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&d), sizeof(d));
        }
        RegCloseKey(hAudioKey);
    }
    DeleteFileW(NOTBAS_SYSBACKUP_INI);
}

int RunUninstallCli(const std::wstring& guid, std::wstring& outMsg) {
    if (guid.empty()) {
        outMsg = L"Geçersiz mikrofon kimliği.";
        return 1;
    }
    UnlinkGuid(guid);
    if (!IsNotBasLinkedAnywhere()) UnregisterEngineDll();
    CleanupOldNotModIfUnused();

    std::wstring svcErr;
    RestartAudioEngineCleanly(svcErr);
    outMsg = L"notbas bağlantısı bu mikrofondan kaldırıldı ve orijinal ses ayarları geri yüklendi.";
    if (!svcErr.empty()) outMsg += L"\n" + svcErr;
    return 0;
}

// Full removal used by the uninstaller: every endpoint (also unplugged ones), one audio restart,
// COM/APO registration removed and the protected-audiodg policy restored.
int RunUninstallAllCli(std::wstring& outMsg) {
    int unlinked = 0;
    for (const auto& g : EnumerateAllCaptureGuids()) {
        if (IsClsidLinkedOnGuid(g, NOTBAS_APO_CLSID_STR) || IsClsidLinkedOnGuid(g, OLD_NOTMOD_CLSID_STR) ||
            GetFileAttributesW(GetBackupFilePath(g).c_str()) != INVALID_FILE_ATTRIBUTES) {
            UnlinkGuid(g);
            ++unlinked;
        }
    }
    UnregisterEngineDll();
    CleanupOldNotModIfUnused();
    RestoreSystemAudioSettings();

    std::wstring svcErr;
    RestartAudioEngineCleanly(svcErr);
    outMsg = L"notbas " + std::to_wstring(unlinked) + L" mikrofondan kaldırıldı; Windows ses ayarları orijinal haline getirildi.";
    if (!svcErr.empty()) outMsg += L"\n" + svcErr;
    return 0;
}

// ── Modern GDI+ Custom UI Controls ────────────────────────────────────────────

enum WidgetAction {
    ACT_NONE = 0,
    ACT_HOW_TO,
    ACT_REFRESH_MICS,
    ACT_CONNECT_MIC,
    ACT_DISCONNECT_MIC,
    ACT_TOGGLE_POWER,
    ACT_HOTKEY,
    ACT_SAVE_PROFILE,
    ACT_DEL_PROFILE,
    ACT_CLOSE_HELP,

    ACT_TOGGLE_BASS,
    ACT_TOGGLE_LIMITER,
    ACT_TOGGLE_GATE,
    ACT_TOGGLE_DELAY,
    ACT_TOGGLE_EQ,
    ACT_TOGGLE_PITCH,
    ACT_TOGGLE_ROBOT,
    ACT_OPEN_UPDATE
};

// Order must match the push order in LayoutWidgets() (m_sliders is indexed by SliderId).
enum SliderId {
    SLD_NONE = -1,
    SLD_GAIN = 0,
    SLD_BASS,
    SLD_DIST,
    SLD_CLIP,
    SLD_LIMITER,
    SLD_GATE,
    SLD_DELAY_TIME,
    SLD_DELAY_FB,
    SLD_PITCH,
    SLD_ROBOT
};

// Logical (96-DPI) layout of the main window; everything is scaled by the monitor DPI at paint time.
static constexpr int LOGICAL_W = 920;
static constexpr int LOGICAL_H = 716;
static const RECT HELP_MODAL_RC { 140, 86, 780, 636 };
static const RECT HELP_CLOSE_RC { 636, 584, 760, 620 };

struct UiButton {
    RECT rc{};
    WidgetAction action = ACT_NONE;
    std::wstring text;
    Gdiplus::Color bg{ 255, 36, 48, 74 };
    Gdiplus::Color bgHover{ 255, 51, 65, 95 };
    Gdiplus::Color fg{ 255, 241, 245, 249 };
    float radius = 10.0f;
    bool visible = true;
};

struct UiToggle {
    RECT rc{};
    WidgetAction action = ACT_NONE;
    bool* statePtr = nullptr;
    Gdiplus::Color onColor{ 255, 16, 185, 129 };
};

struct UiSlider {
    RECT rc{};
    SliderId id = SLD_NONE;
    float minVal = 0.0f;
    float maxVal = 1.0f;
    float value = 0.0f;
    Gdiplus::Color accent{ 255, 99, 102, 241 };
    float defVal = 0.0f;   // double-click / right-click resets to this
    float step = 0.0f;     // > 0 snaps (e.g. whole semitones)
};

// ── Background workers (elevated connect/disconnect, update check) ───────────

struct ElevatedJobResult {
    bool install = true;
    std::wstring guid;
    std::wstring nonce;
    bool finished = false;
    DWORD exitCode = 1;
    bool haveCliResult = false;
    int cliRc = 1;
    std::wstring cliMessage;
    bool normalOk = false, rawOk = false;
    HRESULT lastHr = S_OK;
    LONGLONG hbBefore = 0, hbAfter = 0;
    LONG instAfter = 0;
    LONG engineVersion = 0;
};

struct ElevatedJobCtx {
    HWND hwnd = nullptr;
    HANDLE hProcess = nullptr;
    ElevatedJobResult* res = nullptr;
};

DWORD WINAPI ElevatedJobThread(LPVOID param) {
    auto* ctx = static_cast<ElevatedJobCtx*>(param);
    ElevatedJobResult* res = ctx->res;
    if (ctx->hProcess) {
        res->finished = (WaitForSingleObject(ctx->hProcess, 120000) == WAIT_OBJECT_0);
        GetExitCodeProcess(ctx->hProcess, &res->exitCode);
        CloseHandle(ctx->hProcess);
    }
    res->haveCliResult = ReadResultFile(res->nonce, res->cliRc, res->cliMessage);

    if (res->install && res->finished && res->exitCode == 0) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Sleep(350);
        NotBasSharedState snap{};
        if (ReadStateSnapshot(snap)) res->hbBefore = snap.apo_heartbeat;
        ProbeEngineOnGuid(res->guid, res->normalOk, res->rawOk, res->lastHr);
        if (ReadStateSnapshot(snap)) {
            res->hbAfter = snap.apo_heartbeat;
            res->instAfter = snap.apo_instances;
            res->engineVersion = snap.engine_version;
        }
        CoUninitialize();
    }
    if (!PostMessageW(ctx->hwnd, WM_NOTBAS_JOBDONE, 0, reinterpret_cast<LPARAM>(res))) delete res;
    delete ctx;
    return 0;
}

bool ParseVersionTag(const std::wstring& tag, int& ma, int& mi, int& pa) {
    std::wstring t = tag;
    if (!t.empty() && (t[0] == L'v' || t[0] == L'V')) t.erase(0, 1);
    ma = mi = pa = 0;
    return swscanf_s(t.c_str(), L"%d.%d.%d", &ma, &mi, &pa) >= 2;
}

bool IsNewerThanThisBuild(const std::wstring& tag) {
    int ma, mi, pa;
    if (!ParseVersionTag(tag, ma, mi, pa)) return false;
    if (ma != NOTBAS_VER_MAJOR) return ma > NOTBAS_VER_MAJOR;
    if (mi != NOTBAS_VER_MINOR) return mi > NOTBAS_VER_MINOR;
    return pa > NOTBAS_VER_PATCH;
}

// Asks the GitHub releases API for the latest notbas tag (anonymous, 4 s timeouts, no personal data sent).
bool FetchLatestReleaseTag(std::wstring& outTag) {
    bool ok = false;
    HINTERNET hSession = WinHttpOpen(L"notbas-update-check/" NOTBAS_VERSION_WSTR, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 4000, 4000, 4000, 4000);
    HINTERNET hConnect = WinHttpConnect(hSession, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = hConnect ? WinHttpOpenRequest(hConnect, L"GET", L"/repos/notemov/notbas/releases/latest", nullptr,
                                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (hRequest &&
        WinHttpAddRequestHeaders(hRequest, L"Accept: application/vnd.github+json", static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD) &&
        WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            std::string body;
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
                std::string chunk(avail, '\0');
                DWORD rd = 0;
                if (!WinHttpReadData(hRequest, &chunk[0], avail, &rd) || rd == 0) break;
                body.append(chunk.data(), rd);
                if (body.size() > 512 * 1024) break;
            }
            size_t k = body.find("\"tag_name\"");
            if (k != std::string::npos) {
                size_t q1 = body.find('"', body.find(':', k) + 1);
                size_t q2 = (q1 == std::string::npos) ? std::string::npos : body.find('"', q1 + 1);
                if (q2 != std::string::npos && q2 - q1 < 40) {
                    std::string tag = body.substr(q1 + 1, q2 - q1 - 1);
                    outTag.assign(tag.begin(), tag.end());
                    ok = !outTag.empty();
                }
            }
        }
    }
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

DWORD WINAPI UpdateCheckThread(LPVOID param) {
    HWND hwnd = static_cast<HWND>(param);
    std::wstring tag;
    if (FetchLatestReleaseTag(tag) && IsNewerThanThisBuild(tag)) {
        auto* s = new std::wstring(tag);
        if (!PostMessageW(hwnd, WM_NOTBAS_UPDATE, 0, reinterpret_cast<LPARAM>(s))) delete s;
    }
    return 0;
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

void FillRoundRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, const Gdiplus::Color& fill, const Gdiplus::Color* border = nullptr, float borderW = 1.0f) {
    Gdiplus::GraphicsPath path;
    AddRoundedRect(path, x, y, w, h, r);
    Gdiplus::SolidBrush br(fill);
    g.FillPath(&br, &path);
    if (border) {
        Gdiplus::Pen pen(*border, borderW);
        g.DrawPath(&pen, &path);
    }
}

Gdiplus::Image* LoadEmbeddedLogoImage(HINSTANCE hInst, int resId) {
    HRSRC hRes = FindResourceW(hInst, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hRes) return nullptr;
    DWORD sz = SizeofResource(hInst, hRes);
    HGLOBAL hMem = LoadResource(hInst, hRes);
    if (!hMem || sz == 0) return nullptr;
    const BYTE* ptr = static_cast<const BYTE*>(LockResource(hMem));
    if (!ptr) return nullptr;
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

class NotBasModernApp {
public:
    bool Init(HINSTANCE hInst, bool startMinimized = false) {
        m_hInst = hInst;
        INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
        InitCommonControlsEx(&icc);

        Gdiplus::GdiplusStartupInput gsi;
        Gdiplus::GdiplusStartup(&m_gdipToken, &gsi, nullptr);

        m_hEditBgBrush  = CreateSolidBrush(RGB(15, 23, 42));
        m_hComboBgBrush = CreateSolidBrush(RGB(18, 27, 46));
        m_hFontCtrl     = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        m_hTrayIcon     = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0));
        m_hSmallIcon    = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0));
        m_pLogoImg      = LoadEmbeddedLogoImage(hInst, 105);

        InitBuiltinProfiles();
        OpenSharedState();

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.style         = CS_DBLCLKS;
        wc.lpfnWndProc   = StaticWndProc;
        wc.hInstance     = hInst;
        wc.lpszClassName = WND_CLASS_NAME;
        wc.hbrBackground = nullptr;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon         = m_hTrayIcon ? m_hTrayIcon : LoadIconW(nullptr, IDI_APPLICATION);
        wc.hIconSm       = m_hSmallIcon ? m_hSmallIcon : wc.hIcon;
        RegisterClassExW(&wc);

        m_hwnd = CreateWindowExW(
            0, wc.lpszClassName, APP_TITLE, WND_STYLE,
            CW_USEDEFAULT, CW_USEDEFAULT, WND_W, WND_H, nullptr, nullptr, hInst, this
        );
        if (!m_hwnd) return false;

        BOOL dark = TRUE;
        DwmSetWindowAttribute(m_hwnd, 20, &dark, sizeof(dark));
        FitWindowToDpi(nullptr);

        ShowWindow(m_hwnd, startMinimized ? SW_HIDE : SW_SHOW);
        if (!startMinimized) UpdateWindow(m_hwnd);

        if (m_checkUpdates) {
            HANDLE hThread = CreateThread(nullptr, 0, UpdateCheckThread, m_hwnd, 0, nullptr);
            if (hThread) CloseHandle(hThread);
        }
        return true;
    }

    int Run() {
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0)) {
            if (m_waitingHotkey && (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)) {
                UINT vk = static_cast<UINT>(msg.wParam);
                if (vk == VK_ESCAPE) {
                    m_waitingHotkey = false;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                    continue;
                }
                if (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU && vk != VK_LWIN && vk != VK_RWIN) {
                    m_hotkeyVk = vk;
                    m_waitingHotkey = false;
                    ApplyHotkey();
                    SaveSettings();
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                    continue;
                }
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }

    ~NotBasModernApp() {
        RemoveTrayIcon();
        CloseSharedState();
        if (m_pLogoImg) { delete m_pLogoImg; m_pLogoImg = nullptr; }
        if (m_hEditBgBrush) DeleteObject(m_hEditBgBrush);
        if (m_hComboBgBrush) DeleteObject(m_hComboBgBrush);
        if (m_hFontCtrl) DeleteObject(m_hFontCtrl);
        if (m_hSmallIcon) DestroyIcon(m_hSmallIcon);
        if (m_hTrayIcon) DestroyIcon(m_hTrayIcon);
        if (m_gdipToken) Gdiplus::GdiplusShutdown(m_gdipToken);
    }

private:
    static constexpr int WND_W = LOGICAL_W;
    static constexpr int WND_H = LOGICAL_H;
    static constexpr DWORD WND_STYLE = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;

    int Px(float v) const { return static_cast<int>(lroundf(v * m_scale)); }

    // Scales the whole UI to the monitor DPI, shrinking if needed so the window always fits the work area.
    void FitWindowToDpi(const RECT* suggested) {
        UINT dpi = GetDpiForWindow(m_hwnd);
        if (dpi == 0) dpi = 96;
        HMONITOR mon = suggested ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST) : MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        RECT frame{ 0, 0, 0, 0 };
        AdjustWindowRectExForDpi(&frame, WND_STYLE, FALSE, 0, dpi);
        const int ncW = frame.right - frame.left;
        const int ncH = frame.bottom - frame.top;
        const int workW = mi.rcWork.right - mi.rcWork.left;
        const int workH = mi.rcWork.bottom - mi.rcWork.top;

        float s = dpi / 96.0f;
        const float fitH = static_cast<float>(workH - ncH - 8) / WND_H;
        const float fitW = static_cast<float>(workW - ncW - 8) / WND_W;
        if (fitH < s) s = fitH;
        if (fitW < s) s = fitW;
        if (s < 0.6f) s = 0.6f;
        m_scale = s;

        const int w = Px(static_cast<float>(WND_W)) + ncW;
        const int h = Px(static_cast<float>(WND_H)) + ncH;
        int x, y;
        if (suggested) {
            x = suggested->left;
            y = suggested->top;
        } else {
            x = mi.rcWork.left + (workW - w) / 2;
            y = mi.rcWork.top + (workH - h) / 2;
        }
        if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
        if (y + h > mi.rcWork.bottom) y = mi.rcWork.bottom - h;
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
        SetWindowPos(m_hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        ApplyScaleToNativeControls();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void ApplyScaleToNativeControls() {
        if (!m_cmbMics) return;
        HFONT newFont = CreateFontW(Px(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        auto place = [&](HWND h, int x, int y, int w, int hgt) {
            SetWindowPos(h, nullptr, Px(static_cast<float>(x)), Px(static_cast<float>(y)), Px(static_cast<float>(w)), Px(static_cast<float>(hgt)), SWP_NOZORDER | SWP_NOACTIVATE);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(newFont), TRUE);
        };
        place(m_cmbMics, 122, 95, 430, 220);
        place(m_cmbProfiles, 156, 275, 290, 260);
        place(m_edtProfileName, 462, 278, 198, 26);
        for (HWND cb : { m_cmbMics, m_cmbProfiles }) {
            SendMessageW(cb, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), Px(26));
            SendMessageW(cb, CB_SETITEMHEIGHT, 0, Px(26));
        }
        if (m_hFontCtrl) DeleteObject(m_hFontCtrl);
        m_hFontCtrl = newFont;
    }

    POINT ToLogical(int x, int y) const {
        return { static_cast<LONG>(x / m_scale), static_cast<LONG>(y / m_scale) };
    }

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        NotBasModernApp* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<NotBasModernApp*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        } else {
            self = reinterpret_cast<NotBasModernApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self) return self->WndProc(msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CREATE:
            CreateNativeDropdowns();
            LayoutWidgets();
            LoadUserProfilesAndSettings();
            RefreshMicrophones();
            RefreshProfilesCombo();
            RestoreSavedActiveState();
            ApplyHotkey();
            AddTrayIcon(false);
            CheckExternalCaptureBypass();
            SetTimer(m_hwnd, TIMER_UI_ID, 35, nullptr);
            return 0;

        case WM_NOTBAS_SHOW:
            ShowWindow(m_hwnd, SW_RESTORE);
            ShowWindow(m_hwnd, SW_SHOW);
            SetForegroundWindow(m_hwnd);
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;

        case WM_DPICHANGED:
            FitWindowToDpi(reinterpret_cast<const RECT*>(lp));
            return 0;

        case WM_NOTBAS_JOBDONE:
            OnElevatedJobDone(reinterpret_cast<ElevatedJobResult*>(lp));
            return 0;

        case WM_NOTBAS_UPDATE: {
            auto* tag = reinterpret_cast<std::wstring*>(lp);
            if (tag) {
                m_updateTag = *tag;
                delete tag;
                for (auto& b : m_buttons) {
                    if (b.action == ACT_OPEN_UPDATE) {
                        b.visible = true;
                        b.text = L"⬆ " + m_updateTag + L" mevcut";
                    }
                }
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT sp{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            ScreenToClient(m_hwnd, &sp);
            OnMouseWheel(ToLogical(sp.x, sp.y), GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            POINT pt = ToLogical(static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
            if (!ResetSliderAt(pt)) OnMouseDown(pt.x, pt.y);
            return 0;
        }

        case WM_RBUTTONUP: {
            POINT pt = ToLogical(static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
            ResetSliderAt(pt);
            return 0;
        }

        case WM_NOTBAS_TRAY:
            if (LOWORD(lp) == WM_LBUTTONDBLCLK || LOWORD(lp) == WM_LBUTTONUP) {
                SendMessageW(m_hwnd, WM_NOTBAS_SHOW, 0, 0);
            } else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
                ShowTrayContextMenu();
            }
            return 0;

        case WM_HOTKEY:
            if (wp == HOTKEY_ID) ToggleEffects();
            return 0;

        case WM_TIMER:
            if (wp == TIMER_UI_ID) OnUiTimer();
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            OnPaint();
            return 0;

        case WM_MOUSEMOVE: {
            POINT pt = ToLogical(static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
            OnMouseMove(pt.x, pt.y);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            POINT pt = ToLogical(static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
            OnMouseDown(pt.x, pt.y);
            return 0;
        }

        case WM_LBUTTONUP:
            if (m_draggingSlider != SLD_NONE) {
                m_draggingSlider = SLD_NONE;
                ReleaseCapture();
                SaveSettings();
            }
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && (m_hoverAction != ACT_NONE || m_hoverSlider != SLD_NONE)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_MEASUREITEM: {
            auto* mis = reinterpret_cast<LPMEASUREITEMSTRUCT>(lp);
            if (mis->CtlID == IDC_MIC_COMBO || mis->CtlID == IDC_PROFILE_COMBO) {
                mis->itemHeight = Px(26);
                return TRUE;
            }
            break;
        }

        case WM_DRAWITEM:
            OnDrawComboItem(reinterpret_cast<LPDRAWITEMSTRUCT>(lp));
            return TRUE;

        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(241, 245, 249));
            SetBkColor(hdc, RGB(18, 27, 46));
            return reinterpret_cast<LRESULT>(m_hComboBgBrush);
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(241, 245, 249));
            SetBkColor(hdc, RGB(15, 23, 42));
            return reinterpret_cast<LRESULT>(m_hEditBgBrush);
        }

        case WM_COMMAND:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                if (LOWORD(wp) == IDC_MIC_COMBO) {
                    UpdateLayoutButtonsForSelectedMic();
                    SaveSettings();
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                } else if (LOWORD(wp) == IDC_PROFILE_COMBO) {
                    int sel = static_cast<int>(SendMessageW(m_cmbProfiles, CB_GETCURSEL, 0, 0));
                    if (sel >= 0) {
                        ApplyProfile(sel);
                        int micSel = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
                        bool linked = (micSel >= 0 && micSel < static_cast<int>(m_mics.size())) ? m_mics[micSel].linked : false;
                        if (linked && sel > 0 && !m_isOn) {
                            m_isOn = true;
                            SyncStateToShared();
                            UpdateTrayTooltip();
                        }
                        SaveSettings();
                        InvalidateRect(m_hwnd, nullptr, FALSE);
                    }
                }
            } else if (HIWORD(wp) == 0) {
                switch (LOWORD(wp)) {
                case IDM_TRAY_SHOW:
                    SendMessageW(m_hwnd, WM_NOTBAS_SHOW, 0, 0);
                    break;
                case IDM_TRAY_TOGGLE:
                    ToggleEffects();
                    break;
                case IDM_TRAY_EXIT:
                    m_forceExit = true;
                    m_isOn = false;
                    SyncStateToShared();
                    SaveSettings();
                    DestroyWindow(m_hwnd);
                    break;
                }
            }
            return 0;

        case WM_CLOSE:
            if (m_busy && !m_forceExit) {
                return 0;   // an elevated connect/disconnect is still running
            }
            if (!m_forceExit && m_isOn) {
                ShowWindow(m_hwnd, SW_HIDE);
                if (!m_shownTrayHint) {
                    m_shownTrayHint = true;
                    ShowTrayBalloon(L"notbas arka planda açık", L"Ses efektleri Discord ve oyunlarda çalışmaya devam ediyor. Çıkmak için sağ alttaki simgeye sağ tıklayın.");
                }
                return 0;
            }
            SaveSettings();
            DestroyWindow(m_hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(m_hwnd, TIMER_UI_ID);
            UnregisterHotKey(m_hwnd, HOTKEY_ID);
            RemoveTrayIcon();
            if (m_pShared && !m_isOn) m_pShared->effects_enabled = 0;
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(m_hwnd, msg, wp, lp);
    }

    void AddTrayIcon(bool showBalloon) {
        if (m_trayAdded || !m_hwnd) return;
        NOTIFYICONDATAW nid{ sizeof(nid) };
        nid.hWnd = m_hwnd;
        nid.uID = NOTBAS_TRAY_UID;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_NOTBAS_TRAY;
        nid.hIcon = m_hTrayIcon ? m_hTrayIcon : LoadIconW(nullptr, IDI_APPLICATION);
        StringCchCopyW(nid.szTip, 128, m_isOn ? L"notbas v3 — Efektler Aktif" : L"notbas v3 — Hazır");
        if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            m_trayAdded = true;
            if (showBalloon) ShowTrayBalloon(APP_TITLE, L"Arka planda çalışıyor.");
        }
    }

    void UpdateTrayTooltip() {
        if (!m_trayAdded || !m_hwnd) return;
        NOTIFYICONDATAW nid{ sizeof(nid) };
        nid.hWnd = m_hwnd;
        nid.uID = NOTBAS_TRAY_UID;
        nid.uFlags = NIF_TIP;
        StringCchCopyW(nid.szTip, 128, m_isOn ? L"notbas v3 — Efektler Aktif" : L"notbas v3 — Kapalı");
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    void ShowTrayBalloon(const wchar_t* title, const wchar_t* body) {
        if (!m_trayAdded || !m_hwnd) return;
        NOTIFYICONDATAW nid{ sizeof(nid) };
        nid.hWnd = m_hwnd;
        nid.uID = NOTBAS_TRAY_UID;
        nid.uFlags = NIF_INFO;
        nid.dwInfoFlags = NIIF_INFO;
        StringCchCopyW(nid.szInfoTitle, 64, title);
        StringCchCopyW(nid.szInfo, 256, body);
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    void RemoveTrayIcon() {
        if (!m_trayAdded || !m_hwnd) return;
        NOTIFYICONDATAW nid{ sizeof(nid) };
        nid.hWnd = m_hwnd;
        nid.uID = NOTBAS_TRAY_UID;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        m_trayAdded = false;
    }

    void ShowTrayContextMenu() {
        POINT pt{};
        GetCursorPos(&pt);
        HMENU hMenu = CreatePopupMenu();
        if (!hMenu) return;
        AppendMenuW(hMenu, MF_STRING, IDM_TRAY_SHOW, L"notbas Penceresini Aç");
        AppendMenuW(hMenu, MF_STRING, IDM_TRAY_TOGGLE, m_isOn ? L"Efektleri Duraklat" : L"Efektleri Aç");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING, IDM_TRAY_EXIT, L"Tamamen Çık (Efektleri Kapat)");
        SetForegroundWindow(m_hwnd);
        TrackPopupMenu(hMenu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, m_hwnd, nullptr);
        DestroyMenu(hMenu);
    }

    void CreateNativeDropdowns() {
        m_cmbMics = CreateWindowExW(
            0, L"COMBOBOX", nullptr,
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
            122, 95, 430, 220, m_hwnd, reinterpret_cast<HMENU>(IDC_MIC_COMBO), m_hInst, nullptr);
        SendMessageW(m_cmbMics, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontCtrl), TRUE);
        SendMessageW(m_cmbMics, CB_SETITEMHEIGHT, -1, 26);

        m_cmbProfiles = CreateWindowExW(
            0, L"COMBOBOX", nullptr,
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
            156, 275, 290, 260, m_hwnd, reinterpret_cast<HMENU>(IDC_PROFILE_COMBO), m_hInst, nullptr);
        SendMessageW(m_cmbProfiles, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontCtrl), TRUE);
        SendMessageW(m_cmbProfiles, CB_SETITEMHEIGHT, -1, 26);

        m_edtProfileName = CreateWindowExW(
            0, L"EDIT", L"Özel Modum",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_BORDER,
            462, 278, 198, 26, m_hwnd, reinterpret_cast<HMENU>(IDC_PROFILE_EDIT), m_hInst, nullptr);
        SendMessageW(m_edtProfileName, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontCtrl), TRUE);
    }

    void LayoutWidgets() {
        m_buttons.clear();
        m_buttons.push_back({ { 766, 26, 900, 58 }, ACT_HOW_TO, L"?  Nasıl Çalışır", { 255, 30, 41, 66 }, { 255, 45, 62, 98 }, { 255, 199, 210, 254 }, 16.0f, true });

        m_buttons.push_back({ { 564, 94, 640, 126 }, ACT_REFRESH_MICS, L"Yenile", { 255, 36, 48, 74 }, { 255, 51, 66, 102 }, { 255, 226, 232, 240 }, 10.0f, true });
        m_buttons.push_back({ { 650, 94, 804, 126 }, ACT_CONNECT_MIC, L"Mikrofona Bağla", { 255, 79, 70, 229 }, { 255, 99, 102, 241 }, { 255, 255, 255, 255 }, 10.0f, true });
        m_buttons.push_back({ { 812, 94, 892, 126 }, ACT_DISCONNECT_MIC, L"Kaldır", { 255, 55, 35, 48 }, { 255, 127, 29, 29 }, { 255, 252, 165, 165 }, 10.0f, true });

        m_buttons.push_back({ { 32, 166, 684, 210 }, ACT_TOGGLE_POWER, L"▶   notbas Efektlerini Aç   (F6)", { 255, 16, 185, 129 }, { 255, 5, 150, 105 }, { 255, 255, 255, 255 }, 12.0f, true });
        m_buttons.push_back({ { 698, 166, 888, 210 }, ACT_HOTKEY, L"Tuş Değiştir (F6)", { 255, 36, 48, 74 }, { 255, 51, 66, 102 }, { 255, 226, 232, 240 }, 12.0f, true });

        m_buttons.push_back({ { 670, 275, 780, 307 }, ACT_SAVE_PROFILE, L"+ Kaydet", { 255, 37, 99, 235 }, { 255, 59, 130, 246 }, { 255, 255, 255, 255 }, 9.0f, true });
        m_buttons.push_back({ { 790, 275, 888, 307 }, ACT_DEL_PROFILE, L"Sil", { 255, 36, 48, 74 }, { 255, 127, 29, 29 }, { 255, 226, 232, 240 }, 9.0f, true });

        m_buttons.push_back({ HELP_CLOSE_RC, ACT_CLOSE_HELP, L"Anladım", { 255, 79, 70, 229 }, { 255, 99, 102, 241 }, { 255, 255, 255, 255 }, 10.0f, false });
        m_buttons.push_back({ { 192, 21, 352, 41 }, ACT_OPEN_UPDATE, L"", { 255, 6, 78, 59 }, { 255, 4, 120, 87 }, { 255, 110, 231, 183 }, 6.0f, !m_updateTag.empty() });

        const int c1X = 20, c2X = 468, cardW = 432, rowH = 74;
        int y0 = 332;

        m_sliders.clear();
        m_toggles.clear();

        auto addSlider = [&](SliderId id, int x, int y, int w, float mn, float mx, float val, Gdiplus::Color col, float step = 0.0f) {
            UiSlider s;
            s.rc = { x, y, x + w, y + 24 };
            s.id = id;
            s.minVal = mn;
            s.maxVal = mx;
            s.value = val;
            s.accent = col;
            s.defVal = val;
            s.step = step;
            m_sliders.push_back(s);
        };
        auto addToggle = [&](WidgetAction act, int x, int y, bool* ptr, Gdiplus::Color col) {
            m_toggles.push_back({ { x, y, x + 42, y + 22 }, act, ptr, col });
        };

        addSlider(SLD_GAIN, c1X + 18, y0 + 36, cardW - 36, 0.0f, 50.0f, 1.0f, { 255, 56, 189, 248 });
        addToggle(ACT_TOGGLE_BASS, c2X + 16, y0 + 11, &m_bassOn, { 255, 139, 92, 246 });
        addSlider(SLD_BASS, c2X + 18, y0 + 36, cardW - 36, 0.0f, 30.0f, 0.0f, { 255, 167, 139, 250 });

        int y1 = y0 + rowH;
        addSlider(SLD_DIST, c1X + 18, y1 + 36, cardW - 36, 1.0f, 100.0f, 1.0f, { 255, 245, 158, 11 });
        addSlider(SLD_CLIP, c2X + 18, y1 + 36, cardW - 36, 0.01f, 1.0f, 1.0f, { 255, 244, 63, 94 });

        int y2 = y0 + rowH * 2;
        addToggle(ACT_TOGGLE_LIMITER, c1X + 16, y2 + 11, &m_limiterOn, { 255, 16, 185, 129 });
        addSlider(SLD_LIMITER, c1X + 18, y2 + 36, cardW - 36, 0.10f, 1.0f, 0.80f, { 255, 16, 185, 129 });
        addToggle(ACT_TOGGLE_GATE, c2X + 16, y2 + 11, &m_gateOn, { 255, 56, 189, 248 });
        addSlider(SLD_GATE, c2X + 18, y2 + 36, cardW - 36, 0.001f, 0.050f, 0.005f, { 255, 56, 189, 248 });

        int y3 = y0 + rowH * 3;
        addToggle(ACT_TOGGLE_DELAY, c1X + 16, y3 + 11, &m_delayOn, { 255, 99, 102, 241 });
        addSlider(SLD_DELAY_TIME, c1X + 18, y3 + 36, 188, 0.05f, 1.0f, 0.30f, { 255, 99, 102, 241 });
        addSlider(SLD_DELAY_FB,   c1X + 226, y3 + 36, 188, 0.00f, 0.90f, 0.50f, { 255, 129, 140, 248 });
        addToggle(ACT_TOGGLE_EQ, c2X + 16, y3 + 22, &m_eqOn, { 255, 245, 158, 11 });

        int y4 = y0 + rowH * 4;
        addToggle(ACT_TOGGLE_PITCH, c1X + 16, y4 + 11, &m_pitchOn, { 255, 236, 72, 153 });
        addSlider(SLD_PITCH, c1X + 18, y4 + 36, cardW - 36, NOTBAS_PITCH_MIN, NOTBAS_PITCH_MAX, 0.0f, { 255, 244, 114, 182 }, 1.0f);
        addToggle(ACT_TOGGLE_ROBOT, c2X + 16, y4 + 11, &m_robotOn, { 255, 6, 182, 212 });
        addSlider(SLD_ROBOT, c2X + 18, y4 + 36, cardW - 36, NOTBAS_ROBOT_MIN, NOTBAS_ROBOT_MAX, 50.0f, { 255, 34, 211, 238 }, 1.0f);
    }

    void OnDrawComboItem(LPDRAWITEMSTRUCT dis) {
        if (!dis || dis->itemID == static_cast<UINT>(-1)) return;
        HDC hdc = dis->hDC;
        RECT rc = dis->rcItem;
        bool selected = (dis->itemState & ODS_SELECTED) != 0;

        COLORREF bgCol = selected ? RGB(79, 70, 229) : RGB(18, 27, 46);
        HBRUSH br = CreateSolidBrush(bgCol);
        FillRect(hdc, &rc, br);
        DeleteObject(br);

        HWND hw = (dis->CtlID == IDC_MIC_COMBO) ? m_cmbMics : m_cmbProfiles;
        wchar_t text[256]{};
        SendMessageW(hw, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(text));

        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(241, 245, 249));
        RECT tr = rc;
        tr.left += 10;
        tr.right -= 8;
        DrawTextW(hdc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    void OnPaint() {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(m_hwnd, &ps);

        RECT client{};
        GetClientRect(m_hwnd, &client);
        const int cw = (client.right > 0) ? client.right : 1;
        const int chh = (client.bottom > 0) ? client.bottom : 1;

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP hBmp = CreateCompatibleBitmap(hdc, cw, chh);
        HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

        {
            Gdiplus::Graphics g(memDC);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            g.ScaleTransform(m_scale, m_scale);   // draw in 96-DPI logical units

            Gdiplus::SolidBrush bgBr(Gdiplus::Color(255, 11, 16, 29));
            g.FillRectangle(&bgBr, 0.0f, 0.0f, cw / m_scale + 2.0f, chh / m_scale + 2.0f);

            Gdiplus::FontFamily ff(L"Segoe UI");
            Gdiplus::Font fLogo(&ff, 21, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fBadge(&ff, 12, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fSub(&ff, 13, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fCardTitle(&ff, 14, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fVal(&ff, 13, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fBtn(&ff, 13, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fBigBtn(&ff, 16, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fSmall(&ff, 12, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

            Gdiplus::SolidBrush whiteBr({ 255, 248, 250, 252 });
            Gdiplus::SolidBrush subBr({ 255, 148, 163, 184 });

            // 1. Header
            Gdiplus::StringFormat sfCenter;
            sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
            sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (m_pLogoImg) {
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(m_pLogoImg, 20.0f, 18.0f, 42.0f, 42.0f);
            } else {
                Gdiplus::GraphicsPath logoPath;
                AddRoundedRect(logoPath, 20, 18, 42, 42, 12);
                Gdiplus::LinearGradientBrush logoGrad(Gdiplus::Point(20, 18), Gdiplus::Point(62, 60),
                    Gdiplus::Color(255, 99, 102, 241), Gdiplus::Color(255, 56, 189, 248));
                g.FillPath(&logoGrad, &logoPath);
                g.DrawString(L"N", -1, &fLogo, Gdiplus::RectF(20, 18, 42, 42), &sfCenter, &whiteBr);
            }

            g.DrawString(L"notbas", -1, &fLogo, Gdiplus::PointF(74, 16), &whiteBr);
            FillRoundRect(g, 152, 21, 30, 20, 6, { 255, 37, 48, 79 });
            Gdiplus::SolidBrush accentText({ 255, 129, 140, 248 });
            g.DrawString(L"v3", -1, &fBadge, Gdiplus::RectF(152, 21, 30, 20), &sfCenter, &accentText);
            g.DrawString(L"Sanal Mikrofonsuz  •  Gerçek Zamanlı Ses & Bas Stüdyosu", -1, &fSub, Gdiplus::PointF(75, 43), &subBr);

            DrawHeaderStatusPill(g, fBadge, sfCenter);

            // 2. Mic Selection Card
            Gdiplus::Color cardBg(255, 20, 28, 47);
            Gdiplus::Color cardBorder(255, 38, 51, 77);
            FillRoundRect(g, 20, 78, 880, 62, 12, cardBg, &cardBorder, 1.0f);
            g.DrawString(L"Mikrofon", -1, &fCardTitle, Gdiplus::PointF(36, 99), &whiteBr);

            // 3. Hero Power + VU Card
            FillRoundRect(g, 20, 152, 880, 104, 14, cardBg, &cardBorder, 1.0f);
            const bool engineLive = IsEngineLive(1500);
            const LONG engineVer = (m_pShared && m_pShared->magic == NOTBAS_STATE_MAGIC) ? m_pShared->engine_version : 0;
            if (m_bypassSuspected) {
                Gdiplus::SolidBrush warnBr({ 255, 251, 191, 36 });
                g.DrawString(L"⚠ Harici uygulama (Discord vb.) ses motorunu atlıyor: Özel Mod → 'Sistem Ses Girişi İşlemeyi Atla' = Kapalı & Ses Alt Sistemi = Standard yapın.",
                    -1, &fSmall, Gdiplus::PointF(34, 218), &warnBr);
            } else if (engineLive && engineVer < NOTBAS_ENGINE_VERSION) {
                Gdiplus::SolidBrush warnBr({ 255, 251, 191, 36 });
                g.DrawString(L"⚠ Mikrofondaki ses motoru eski sürüm: Ses Değiştirici ve Robot için 'Mikrofona Bağlı' butonuna basıp motoru güncelleyin.",
                    -1, &fSmall, Gdiplus::PointF(34, 218), &warnBr);
            } else {
                wchar_t vuText[160];
                if (engineLive && engineVer >= NOTBAS_ENGINE_VERSION) {
                    StringCchPrintfW(vuText, 160, L"Canlı Mikrofon Seviyesi   •   Giriş: %d%%   |   Çıkış: %d%%   |   Motor v%ld.%ld  •  DSP yükü %%%.1f",
                        static_cast<int>(fminf(m_currentPeak * 100.0f, 100.0f)),
                        static_cast<int>(fminf(m_lastOutPeak * 100.0f, 100.0f)),
                        engineVer / 10000, (engineVer / 100) % 100, m_pShared->dsp_load);
                } else {
                    StringCchPrintfW(vuText, 160, L"Canlı Mikrofon Seviyesi   •   Giriş: %d%%   |   Çıkış: %d%%",
                        static_cast<int>(fminf(m_currentPeak * 100.0f, 100.0f)),
                        static_cast<int>(fminf(m_lastOutPeak * 100.0f, 100.0f)));
                }
                g.DrawString(vuText, -1, &fSmall, Gdiplus::PointF(34, 218), &subBr);
            }
            FillRoundRect(g, 34, 239, 852, 8, 4, { 255, 11, 16, 29 });
            float showPeak = (m_isOn && m_lastOutPeak > m_currentPeak) ? m_lastOutPeak : m_currentPeak;
            float vuFill = fminf(showPeak * 1.4f, 1.0f);
            if (vuFill > 0.005f) {
                Gdiplus::Color vuCol(255, 56, 189, 248);
                if (showPeak > 0.7f) vuCol = { 255, 239, 68, 68 };
                else if (showPeak > 0.4f) vuCol = { 255, 245, 158, 11 };
                FillRoundRect(g, 34, 239, 852.0f * vuFill, 8, 4, vuCol);
            }

            // 4. Profiles Card
            FillRoundRect(g, 20, 266, 880, 52, 12, cardBg, &cardBorder, 1.0f);
            g.DrawString(L"Hazır Modlar", -1, &fCardTitle, Gdiplus::PointF(36, 282), &whiteBr);

            // 5. 2x5 Effect Cards
            DrawEffectCards(g, fCardTitle, fVal, fSmall);

            // 6. All Interactive Buttons, Toggles & Sliders
            DrawAllButtons(g, fBtn, fBigBtn);
            DrawAllToggles(g);
            DrawAllSliders(g);

            // 7. Optional How-It-Works Modal Overlay
            if (m_showHelp) {
                DrawHelpOverlay(g, fLogo, fCardTitle, fSub, fBtn);
            }

            // 8. Busy overlay while the elevated helper reconfigures Windows audio
            if (m_busy) {
                DrawBusyOverlay(g, fCardTitle, fSub);
            }
        }

        BitBlt(hdc, 0, 0, cw, chh, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(hBmp);
        DeleteDC(memDC);
        EndPaint(m_hwnd, &ps);
    }

    void DrawHeaderStatusPill(Gdiplus::Graphics& g, Gdiplus::Font& fBadge, Gdiplus::StringFormat& sfCenter) {
        std::wstring text = L"● Mikrofona Bağlı Değil";
        Gdiplus::Color bg(255, 67, 40, 24);
        Gdiplus::Color fg(255, 251, 191, 36);

        int sel = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
        bool linked = (sel >= 0 && sel < static_cast<int>(m_mics.size())) ? m_mics[sel].linked : false;

        if (linked) {
            bool live = (m_pShared && m_pShared->magic == NOTBAS_STATE_MAGIC && m_pShared->last_tick_ms > 0 &&
                         (GetTickCount64() - m_pShared->last_tick_ms) < 1500);
            if (live) {
                wchar_t buf[96];
                StringCchPrintfW(buf, 96, L"● Canlı • %u Hz", m_pShared->active_sample_rate);
                text = buf;
                bg = m_isOn ? Gdiplus::Color(255, 16, 65, 52) : Gdiplus::Color(255, 22, 52, 82);
                fg = m_isOn ? Gdiplus::Color(255, 52, 211, 153) : Gdiplus::Color(255, 56, 189, 248);
            } else if (m_bypassSuspected) {
                text = L"● Discord Atlıyor";
                bg = { 255, 67, 40, 24 };
                fg = { 255, 251, 191, 36 };
            } else {
                text = L"● notbas Hazır (Bağlı)";
                bg = { 255, 22, 52, 82 };
                fg = { 255, 56, 189, 248 };
            }
        }
        FillRoundRect(g, 566, 26, 188, 32, 16, bg);
        Gdiplus::SolidBrush br(fg);
        g.DrawString(text.c_str(), -1, &fBadge, Gdiplus::RectF(566, 26, 188, 32), &sfCenter, &br);
    }

    void DrawEffectCards(Gdiplus::Graphics& g, Gdiplus::Font& fTitle, Gdiplus::Font& fVal, Gdiplus::Font& fSmall) {
        const int c1X = 20, c2X = 468, cardW = 432, cardH = 66, rowH = 74;
        int y0 = 332;

        Gdiplus::Color cardBg(255, 20, 28, 47);
        Gdiplus::Color cardBorder(255, 38, 51, 77);
        Gdiplus::SolidBrush whiteBr({ 255, 241, 245, 249 });
        Gdiplus::SolidBrush subBr({ 255, 148, 163, 184 });

        struct CardMeta {
            int x, y;
            bool hasToggle;
            const wchar_t* title;
            std::wstring valStr;
            Gdiplus::Color dot;
        };

        wchar_t bGain[32], bBass[32], bDist[32], bClip[32], bLim[32], bGate[32], bDel[48], bPitch[48], bRobot[32];
        const int semi = static_cast<int>(lroundf(m_sliders[SLD_PITCH].value));
        if (semi == 0) StringCchCopyW(bPitch, 48, L"0 (doğal ses)");
        else StringCchPrintfW(bPitch, 48, L"%+d yarım ton  •  %s", semi, semi < 0 ? L"kalın" : L"ince");
        StringCchPrintfW(bRobot, 32, L"%.0f Hz", m_sliders[SLD_ROBOT].value);
        StringCchPrintfW(bGain, 32, L"%.1fx", m_sliders[SLD_GAIN].value);
        StringCchPrintfW(bBass, 32, L"+%.1f dB", m_sliders[SLD_BASS].value);
        StringCchPrintfW(bDist, 32, L"%.1fx", m_sliders[SLD_DIST].value);
        StringCchPrintfW(bClip, 32, L"%.2f", m_sliders[SLD_CLIP].value);
        StringCchPrintfW(bLim,  32, L"Eşik %.2f", m_sliders[SLD_LIMITER].value);
        StringCchPrintfW(bGate, 32, L"%.3f", m_sliders[SLD_GATE].value);
        StringCchPrintfW(bDel,  48, L"%.2fs  •  %%%d", m_sliders[SLD_DELAY_TIME].value, static_cast<int>(m_sliders[SLD_DELAY_FB].value * 100.0f));

        CardMeta cards[10] = {
            { c1X, y0,          false, L"Ses Seviyesi (Gain)",    bGain, { 255, 56, 189, 248 } },
            { c2X, y0,          true,  L"Derin Bas (Bass Boost)", bBass, { 255, 167, 139, 250 } },
            { c1X, y0 + rowH,   false, L"Bozukluk (Distortion)",  bDist, { 255, 245, 158, 11 } },
            { c2X, y0 + rowH,   false, L"Kırılma (Clipping)",     bClip, { 255, 244, 63, 94 } },
            { c1X, y0 + rowH*2, true,  L"Limiter (Tavan)",        bLim,  { 255, 16, 185, 129 } },
            { c2X, y0 + rowH*2, true,  L"Noise Gate (Gürültü)",   bGate, { 255, 56, 189, 248 } },
            { c1X, y0 + rowH*3, true,  L"Delay (Yankı)",          bDel,  { 255, 129, 140, 248 } },
            { c2X, y0 + rowH*3, true,  L"EQ Telsiz Efekti",       m_eqOn ? L"Aktif" : L"Kapalı", { 255, 245, 158, 11 } },
            { c1X, y0 + rowH*4, true,  L"Ses Değiştirici",        bPitch, { 255, 244, 114, 182 } },
            { c2X, y0 + rowH*4, true,  L"Robot Ses",              bRobot, { 255, 34, 211, 238 } }
        };

        Gdiplus::StringFormat sfRight;
        sfRight.SetAlignment(Gdiplus::StringAlignmentFar);

        for (int i = 0; i < 10; ++i) {
            const auto& c = cards[i];
            FillRoundRect(g, static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(cardW), static_cast<float>(cardH), 12.0f, cardBg, &cardBorder, 1.0f);

            int titleX = c.hasToggle ? (c.x + 68) : (c.x + 32);
            int titleY = (i == 7) ? (c.y + 24) : (c.y + 11);

            if (!c.hasToggle) {
                Gdiplus::SolidBrush dotBr(c.dot);
                g.FillEllipse(&dotBr, c.x + 18, titleY + 5, 8, 8);
            }
            g.DrawString(c.title, -1, &fTitle, Gdiplus::PointF(static_cast<float>(titleX), static_cast<float>(titleY)), &whiteBr);

            Gdiplus::SolidBrush valBr(c.dot);
            g.DrawString(c.valStr.c_str(), -1, &fVal, Gdiplus::RectF(static_cast<float>(c.x + 200), static_cast<float>(titleY), static_cast<float>(cardW - 218), 22.0f), &sfRight, &valBr);

            if (i == 7) {
                g.DrawString(L"Telsiz / polis telsizi frekans kesimi uygular.", -1, &fSmall, Gdiplus::PointF(static_cast<float>(c.x + 68), static_cast<float>(c.y + 44)), &subBr);
            }
        }
    }

    void DrawAllButtons(Gdiplus::Graphics& g, Gdiplus::Font& fBtn, Gdiplus::Font& fBigBtn) {
        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        for (const auto& b : m_buttons) {
            if (!b.visible || (b.action == ACT_HOW_TO && b.text.empty())) continue;
            if (b.action == ACT_CLOSE_HELP && !m_showHelp) continue;

            bool hovered = (m_hoverAction == b.action);
            Gdiplus::Color col = hovered ? b.bgHover : b.bg;

            std::wstring txt = b.text;
            if (b.action == ACT_TOGGLE_POWER) {
                std::wstring k = KeyNameFromVk(m_hotkeyVk);
                if (m_isOn) {
                    col = hovered ? Gdiplus::Color(255, 220, 38, 38) : Gdiplus::Color(255, 239, 68, 68);
                    txt = L"■   notbas Efektlerini Kapat   (" + k + L")";
                } else {
                    col = hovered ? Gdiplus::Color(255, 5, 150, 105) : Gdiplus::Color(255, 16, 185, 129);
                    txt = L"▶   notbas Efektlerini Aç   (" + k + L")";
                }
            } else if (b.action == ACT_HOTKEY) {
                txt = m_waitingHotkey ? L"Bir Tuşa Basın... (ESC)" : (L"Tuş: " + KeyNameFromVk(m_hotkeyVk) + L"  (Değiştir)");
            }

            Gdiplus::Color border = hovered ? Gdiplus::Color(255, 129, 140, 248) : Gdiplus::Color(255, 51, 65, 85);
            FillRoundRect(g, static_cast<float>(b.rc.left), static_cast<float>(b.rc.top),
                static_cast<float>(b.rc.right - b.rc.left), static_cast<float>(b.rc.bottom - b.rc.top),
                b.radius, col, &border, 1.0f);

            Gdiplus::SolidBrush fgBr(b.fg);
            Gdiplus::Font& fn = (b.action == ACT_TOGGLE_POWER) ? fBigBtn : fBtn;
            g.DrawString(txt.c_str(), -1, &fn,
                Gdiplus::RectF(static_cast<float>(b.rc.left), static_cast<float>(b.rc.top),
                    static_cast<float>(b.rc.right - b.rc.left), static_cast<float>(b.rc.bottom - b.rc.top)),
                &sfCenter, &fgBr);
        }
    }

    void DrawAllToggles(Gdiplus::Graphics& g) {
        for (const auto& t : m_toggles) {
            bool on = t.statePtr ? *t.statePtr : false;
            Gdiplus::Color track = on ? t.onColor : Gdiplus::Color(255, 51, 65, 85);
            FillRoundRect(g, static_cast<float>(t.rc.left), static_cast<float>(t.rc.top), 42.0f, 22.0f, 11.0f, track);
            float knobX = on ? static_cast<float>(t.rc.left + 23) : static_cast<float>(t.rc.left + 3);
            Gdiplus::SolidBrush knobBr({ 255, 255, 255, 255 });
            g.FillEllipse(&knobBr, knobX, static_cast<float>(t.rc.top + 3), 16.0f, 16.0f);
        }
    }

    void DrawAllSliders(Gdiplus::Graphics& g) {
        for (const auto& s : m_sliders) {
            float t = (s.value - s.minVal) / (s.maxVal - s.minVal);
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;

            float x = static_cast<float>(s.rc.left);
            float w = static_cast<float>(s.rc.right - s.rc.left);
            float cy = static_cast<float>(s.rc.top + 12);

            FillRoundRect(g, x, cy - 3.0f, w, 6.0f, 3.0f, { 255, 11, 16, 29 });
            float fillW = w * t;
            if (s.minVal < 0.0f && s.maxVal > 0.0f) {
                // Bipolar slider (pitch): fill from the centre mark towards the knob.
                const float zx = x + w * (-s.minVal / (s.maxVal - s.minVal));
                const float kx0 = x + fillW;
                const float left = (kx0 < zx) ? kx0 : zx;
                const float width = fabsf(kx0 - zx);
                Gdiplus::SolidBrush tick({ 255, 71, 85, 105 });
                g.FillRectangle(&tick, zx - 1.0f, cy - 7.0f, 2.0f, 14.0f);
                if (width > 2.0f) FillRoundRect(g, left, cy - 3.0f, width, 6.0f, 3.0f, s.accent);
            } else if (fillW > 2.0f) {
                FillRoundRect(g, x, cy - 3.0f, fillW, 6.0f, 3.0f, s.accent);
            }

            float kx = x + fillW;
            bool active = (m_draggingSlider == s.id || m_hoverSlider == s.id);
            float kr = active ? 8.5f : 7.0f;
            if (active) {
                Gdiplus::SolidBrush glow(Gdiplus::Color(70, s.accent.GetR(), s.accent.GetG(), s.accent.GetB()));
                g.FillEllipse(&glow, kx - 13.0f, cy - 13.0f, 26.0f, 26.0f);
            }
            Gdiplus::SolidBrush knobBr({ 255, 248, 250, 252 });
            g.FillEllipse(&knobBr, kx - kr, cy - kr, kr * 2.0f, kr * 2.0f);
        }
    }

    void DrawBusyOverlay(Gdiplus::Graphics& g, Gdiplus::Font& fTitle, Gdiplus::Font& fBody) {
        Gdiplus::SolidBrush dim({ 190, 5, 8, 16 });
        g.FillRectangle(&dim, 0, 0, WND_W, WND_H);
        Gdiplus::Color cardBg(255, 20, 28, 47);
        Gdiplus::Color cardBr(255, 99, 102, 241);
        FillRoundRect(g, 230, 292, 460, 112, 16, cardBg, &cardBr, 1.5f);

        // Spinner
        const float angle = static_cast<float>((GetTickCount64() - m_busyStart) % 1080) / 3.0f;
        Gdiplus::Pen track(Gdiplus::Color(255, 38, 51, 77), 5.0f);
        Gdiplus::Pen arc(Gdiplus::Color(255, 129, 140, 248), 5.0f);
        arc.SetStartCap(Gdiplus::LineCapRound);
        arc.SetEndCap(Gdiplus::LineCapRound);
        g.DrawEllipse(&track, 258.0f, 326.0f, 44.0f, 44.0f);
        g.DrawArc(&arc, 258.0f, 326.0f, 44.0f, 44.0f, angle, 100.0f);

        Gdiplus::SolidBrush whiteBr({ 255, 248, 250, 252 });
        Gdiplus::SolidBrush subBr({ 255, 148, 163, 184 });
        g.DrawString(m_busyTitle.c_str(), -1, &fTitle, Gdiplus::PointF(322, 322), &whiteBr);
        g.DrawString(L"Windows ses servisi yeniden başlatılıyor ve motor\ndoğrulanıyor. Bu birkaç saniye sürebilir.", -1, &fBody,
            Gdiplus::PointF(322, 346), &subBr);
    }

    void DrawHelpOverlay(Gdiplus::Graphics& g, Gdiplus::Font& fTitle, Gdiplus::Font& fSubHead, Gdiplus::Font& fBody, Gdiplus::Font& fBtn) {
        Gdiplus::SolidBrush dim({ 200, 5, 8, 16 });
        g.FillRectangle(&dim, 0, 0, WND_W, WND_H);

        Gdiplus::Color cardBg(255, 20, 28, 47);
        Gdiplus::Color cardBr(255, 99, 102, 241);
        const RECT& m = HELP_MODAL_RC;
        FillRoundRect(g, static_cast<float>(m.left), static_cast<float>(m.top), static_cast<float>(m.right - m.left), static_cast<float>(m.bottom - m.top), 16, cardBg, &cardBr, 1.5f);

        Gdiplus::SolidBrush whiteBr({ 255, 248, 250, 252 });
        Gdiplus::SolidBrush subBr({ 255, 203, 213, 225 });
        Gdiplus::SolidBrush accentBr({ 255, 129, 140, 248 });

        const float x = static_cast<float>(m.left + 32);
        g.DrawString(L"notbas v3 — Nasıl Çalışır?", -1, &fTitle, Gdiplus::PointF(x, static_cast<float>(m.top + 24)), &whiteBr);

        struct Item { const wchar_t* head; const wchar_t* body; float h; };
        const Item items[] = {
            { L"1. Sanal Mikrofon Yok",
              L"notbas ek bir sanal kablo veya sahte mikrofon oluşturmaz;\nWindows ses motoru içinde gerçek mikrofonunu işler.", 70 },
            { L"2. Tek Seferlik Bağlama ve Arka Plan",
              L"Mikrofonunu seçip 'Mikrofona Bağla' de. Efektler açıkken pencereyi\nkapatsan bile sistem tepsisinde çalışmaya devam eder (F6 = aç/kapat).", 70 },
            { L"3. Yeni: Ses Değiştirici ve Robot Ses",
              L"Ses Değiştirici sesini ±12 yarım ton kalınlaştırır/inceltir, Robot metalik ses\nverir. Slider üzerinde fare tekerleği = ince ayar, çift tık = varsayılana dön.", 70 },
            { L"4. Discord Ayarı (Önemli)",
              L"Giriş aygıtı olarak normal mikrofonunu seç. Ses değişmiyorsa Ses ve Görüntü >\nÖzel Mod → 'Sistem Ses Girişi İşlemeyi Atla' = Kapalı, Krisp = Kapalı,\nSes Alt Sistemi = Standard yap.", 88 },
            { L"5. Windows Ses Kontrolü",
              L"Ayarlar > Sistem > Ses > Mikrofon bölümünde 'Ses geliştirmeleri'\n= Cihaz Varsayılan Efektleri olmalıdır.", 70 },
        };
        float y = static_cast<float>(m.top + 70);
        for (const auto& it : items) {
            g.DrawString(it.head, -1, &fSubHead, Gdiplus::PointF(x, y), &accentBr);
            g.DrawString(it.body, -1, &fBody, Gdiplus::PointF(x, y + 21), &subBr);
            y += it.h;
        }

        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        bool hov = (m_hoverAction == ACT_CLOSE_HELP);
        const RECT& c = HELP_CLOSE_RC;
        Gdiplus::RectF cr(static_cast<float>(c.left), static_cast<float>(c.top), static_cast<float>(c.right - c.left), static_cast<float>(c.bottom - c.top));
        FillRoundRect(g, cr.X, cr.Y, cr.Width, cr.Height, 10, hov ? Gdiplus::Color(255, 99, 102, 241) : Gdiplus::Color(255, 79, 70, 229));
        g.DrawString(L"Anladım", -1, &fBtn, cr, &sfCenter, &whiteBr);
        Gdiplus::SolidBrush verBr({ 255, 100, 116, 139 });
        g.DrawString(L"notbas " NOTBAS_VERSION_WSTR L"  •  MIT  •  github.com/notemov/notbas", -1, &fBody,
            Gdiplus::PointF(x, static_cast<float>(c.top + 9)), &verBr);
    }

    void OnMouseMove(int x, int y) {
        POINT pt{ x, y };

        if (m_draggingSlider != SLD_NONE) {
            UpdateSliderFromMouse(m_draggingSlider, x);
            return;
        }

        WidgetAction oldAct = m_hoverAction;
        SliderId oldSld = m_hoverSlider;
        m_hoverAction = ACT_NONE;
        m_hoverSlider = SLD_NONE;

        if (m_busy) {
            // no hover feedback while the busy overlay is shown
        } else if (m_showHelp) {
            if (PtInRect(&HELP_CLOSE_RC, pt)) m_hoverAction = ACT_CLOSE_HELP;
        } else {
            for (const auto& b : m_buttons) {
                if (!b.visible || b.action == ACT_CLOSE_HELP) continue;
                if (PtInRect(&b.rc, pt)) { m_hoverAction = b.action; break; }
            }
            if (m_hoverAction == ACT_NONE) {
                for (const auto& t : m_toggles) {
                    if (PtInRect(&t.rc, pt)) { m_hoverAction = t.action; break; }
                }
            }
            if (m_hoverAction == ACT_NONE) {
                for (const auto& s : m_sliders) {
                    if (PtInRect(&s.rc, pt)) { m_hoverSlider = s.id; break; }
                }
            }
        }

        if (oldAct != m_hoverAction || oldSld != m_hoverSlider) {
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }

    void OnMouseWheel(POINT pt, int delta) {
        if (m_busy || m_showHelp) return;
        for (auto& s : m_sliders) {
            RECT hit = s.rc;
            InflateRect(&hit, 0, 10);
            if (!PtInRect(&hit, pt)) continue;
            const float inc = (s.step > 0.0f) ? s.step : (s.maxVal - s.minVal) / 100.0f;
            float v = s.value + inc * (static_cast<float>(delta) / WHEEL_DELTA);
            if (s.step > 0.0f) v = roundf(v / s.step) * s.step;
            if (v < s.minVal) v = s.minVal;
            if (v > s.maxVal) v = s.maxVal;
            s.value = v;
            SyncStateToShared();
            SaveSettings();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }
    }

    bool ResetSliderAt(POINT pt) {
        if (m_busy || m_showHelp) return false;
        for (auto& s : m_sliders) {
            if (!PtInRect(&s.rc, pt)) continue;
            s.value = s.defVal;
            SyncStateToShared();
            SaveSettings();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        return false;
    }

    void OnMouseDown(int x, int y) {
        POINT pt{ x, y };
        if (m_busy) return;

        if (m_showHelp) {
            if (PtInRect(&HELP_CLOSE_RC, pt) || !PtInRect(&HELP_MODAL_RC, pt)) {
                m_showHelp = false;
                SetNativeControlsVisible(true);
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return;
        }

        for (const auto& s : m_sliders) {
            if (PtInRect(&s.rc, pt)) {
                m_draggingSlider = s.id;
                SetCapture(m_hwnd);
                UpdateSliderFromMouse(s.id, x);
                return;
            }
        }

        for (const auto& t : m_toggles) {
            if (PtInRect(&t.rc, pt)) {
                HandleAction(t.action);
                return;
            }
        }

        for (const auto& b : m_buttons) {
            if (!b.visible || b.action == ACT_CLOSE_HELP) continue;
            if (PtInRect(&b.rc, pt)) {
                HandleAction(b.action);
                return;
            }
        }
    }

    void SetNativeControlsVisible(bool vis) {
        int cmd = vis ? SW_SHOW : SW_HIDE;
        ShowWindow(m_cmbMics, cmd);
        ShowWindow(m_cmbProfiles, cmd);
        ShowWindow(m_edtProfileName, cmd);
    }

    void UpdateSliderFromMouse(SliderId id, int mouseX) {
        auto& s = m_sliders[id];
        float w = static_cast<float>(s.rc.right - s.rc.left);
        float t = static_cast<float>(mouseX - s.rc.left) / w;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        s.value = s.minVal + t * (s.maxVal - s.minVal);
        if (s.step > 0.0f) s.value = roundf(s.value / s.step) * s.step;
        SyncStateToShared();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void HandleAction(WidgetAction act) {
        switch (act) {
        case ACT_HOW_TO:
            m_showHelp = true;
            SetNativeControlsVisible(false);
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case ACT_CLOSE_HELP:
            m_showHelp = false;
            SetNativeControlsVisible(true);
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case ACT_REFRESH_MICS:
            RefreshMicrophones();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case ACT_CONNECT_MIC:
            LaunchElevatedAction(L"--install-guid");
            break;
        case ACT_DISCONNECT_MIC:
            LaunchElevatedAction(L"--uninstall-guid");
            break;
        case ACT_TOGGLE_POWER:
            ToggleEffects();
            break;
        case ACT_HOTKEY:
            m_waitingHotkey = true;
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case ACT_SAVE_PROFILE:
            SaveCurrentAsProfile();
            break;
        case ACT_DEL_PROFILE:
            DeleteSelectedProfile();
            break;
        case ACT_TOGGLE_BASS:
            m_bassOn = !m_bassOn; SyncStateToShared(); SaveSettings(); InvalidateRect(m_hwnd, nullptr, FALSE); break;
        case ACT_TOGGLE_LIMITER:
            m_limiterOn = !m_limiterOn; SyncStateToShared(); SaveSettings(); InvalidateRect(m_hwnd, nullptr, FALSE); break;
        case ACT_TOGGLE_GATE:
            m_gateOn = !m_gateOn; SyncStateToShared(); SaveSettings(); InvalidateRect(m_hwnd, nullptr, FALSE); break;
        case ACT_TOGGLE_DELAY:
            m_delayOn = !m_delayOn; SyncStateToShared(); SaveSettings(); InvalidateRect(m_hwnd, nullptr, FALSE); break;
        case ACT_TOGGLE_EQ:
            m_eqOn = !m_eqOn; SyncStateToShared(); SaveSettings(); InvalidateRect(m_hwnd, nullptr, FALSE); break;
        case ACT_TOGGLE_PITCH:
            m_pitchOn = !m_pitchOn;
            if (m_pitchOn && fabsf(m_sliders[SLD_PITCH].value) < 0.5f) m_sliders[SLD_PITCH].value = -4.0f;  // audible right away
            SyncStateToShared(); SaveSettings(); InvalidateRect(m_hwnd, nullptr, FALSE); break;
        case ACT_TOGGLE_ROBOT:
            m_robotOn = !m_robotOn; SyncStateToShared(); SaveSettings(); InvalidateRect(m_hwnd, nullptr, FALSE); break;
        case ACT_OPEN_UPDATE:
            ShellExecuteW(m_hwnd, L"open", RELEASES_URL, nullptr, nullptr, SW_SHOWNORMAL);
            break;
        default: break;
        }
    }

    void RefreshMicrophones() {
        m_mics = EnumerateActiveMicrophones();
        SendMessageW(m_cmbMics, CB_RESETCONTENT, 0, 0);
        int preferred = 0;
        for (size_t i = 0; i < m_mics.size(); ++i) {
            std::wstring label = m_mics[i].friendlyName + (m_mics[i].linked ? L"  (Bağlı)" : L"  (Bağlı Değil)");
            SendMessageW(m_cmbMics, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            if (!m_savedMicGuid.empty() && EqualsIgnoreCase(m_mics[i].guid, m_savedMicGuid)) {
                preferred = static_cast<int>(i);
            } else if (m_mics[i].linked && m_savedMicGuid.empty()) {
                preferred = static_cast<int>(i);
            }
        }
        if (!m_mics.empty()) SendMessageW(m_cmbMics, CB_SETCURSEL, preferred, 0);
        UpdateLayoutButtonsForSelectedMic();
    }

    void UpdateLayoutButtonsForSelectedMic() {
        int sel = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
        bool linked = (sel >= 0 && sel < static_cast<int>(m_mics.size())) ? m_mics[sel].linked : false;
        for (auto& b : m_buttons) {
            if (b.action == ACT_CONNECT_MIC) {
                b.text = linked ? L"✓ Mikrofona Bağlı" : L"Mikrofona Bağla";
                b.rc.right = linked ? 804 : 892;
                b.bg = linked ? Gdiplus::Color(255, 16, 100, 75) : Gdiplus::Color(255, 79, 70, 229);
                b.bgHover = linked ? Gdiplus::Color(255, 16, 125, 92) : Gdiplus::Color(255, 99, 102, 241);
            } else if (b.action == ACT_DISCONNECT_MIC) {
                b.visible = linked;
            }
        }
    }

    // Starts the elevated helper (UAC) and waits for it on a worker thread so the window never freezes.
    void LaunchElevatedAction(const wchar_t* flag) {
        if (m_busy) return;
        int sel = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
        if (sel < 0 || sel >= static_cast<int>(m_mics.size())) {
            MessageBoxW(m_hwnd, L"Lütfen listeden bir mikrofon seçin.", APP_TITLE, MB_ICONWARNING);
            return;
        }
        const bool install = (wcscmp(flag, L"--install-guid") == 0);
        std::wstring selGuid = m_mics[sel].guid;
        std::wstring nonce = std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(GetCurrentProcessId());
        wchar_t selfPath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
        std::wstring args = std::wstring(flag) + L" \"" + selGuid + L"\" --quiet --nonce " + nonce;

        SHELLEXECUTEINFOW sei{ sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = m_hwnd;
        sei.lpVerb = L"runas";
        sei.lpFile = selfPath;
        sei.lpParameters = args.c_str();
        sei.nShow = SW_HIDE;

        if (!ShellExecuteExW(&sei)) {
            if (GetLastError() == ERROR_CANCELLED) return;
            MessageBoxW(m_hwnd, L"Yönetici izni başlatılamadı.", APP_TITLE, MB_ICONERROR);
            return;
        }

        auto* res = new ElevatedJobResult();
        res->install = install;
        res->guid = selGuid;
        res->nonce = nonce;
        auto* ctx = new ElevatedJobCtx();
        ctx->hwnd = m_hwnd;
        ctx->hProcess = sei.hProcess;
        ctx->res = res;

        m_busy = true;
        m_busyStart = GetTickCount64();
        m_busyTitle = install ? L"notbas mikrofona bağlanıyor..." : L"notbas mikrofondan kaldırılıyor...";
        m_draggingSlider = SLD_NONE;
        SetNativeControlsVisible(false);
        InvalidateRect(m_hwnd, nullptr, FALSE);

        HANDLE hThread = CreateThread(nullptr, 0, ElevatedJobThread, ctx, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        } else {
            ElevatedJobThread(ctx);   // fallback: synchronous (posts WM_NOTBAS_JOBDONE itself)
        }
    }

    void OnElevatedJobDone(ElevatedJobResult* res) {
        if (!res) return;
        m_busy = false;
        SetNativeControlsVisible(!m_showHelp);
        CloseSharedState();
        OpenSharedState();
        m_savedMicGuid = res->guid;
        RefreshMicrophones();

        if (!res->finished) {
            MessageBoxW(m_hwnd, L"Yönetici işlemi beklenenden uzun sürdü. Birkaç saniye sonra 'Yenile' butonuna basın;\n"
                                L"sorun sürerse bilgisayarı yeniden başlatın.", APP_TITLE, MB_ICONWARNING);
        } else if (!res->install) {
            m_isOn = false;
            SyncStateToShared();
            UpdateTrayTooltip();
            SaveSettings();
            std::wstring msg = res->haveCliResult ? res->cliMessage : L"notbas bu mikrofondan kaldırıldı.";
            MessageBoxW(m_hwnd, msg.c_str(), APP_TITLE, (res->exitCode == 0) ? MB_ICONINFORMATION : MB_ICONERROR);
        } else if (res->exitCode != 0) {
            std::wstring msg = res->haveCliResult ? res->cliMessage : (L"Bağlama başarısız oldu (Kod: " + std::to_wstring(res->exitCode) + L").");
            MessageBoxW(m_hwnd, msg.c_str(), APP_TITLE, MB_ICONERROR);
        } else if (res->hbAfter > res->hbBefore || res->normalOk || res->rawOk || res->instAfter > 0) {
            int curProf = static_cast<int>(SendMessageW(m_cmbProfiles, CB_GETCURSEL, 0, 0));
            if (curProf <= 0 && m_profiles.size() > 1) {
                SendMessageW(m_cmbProfiles, CB_SETCURSEL, 1, 0);
                ApplyProfile(1);
            }
            m_isOn = true;
            SyncStateToShared();
            UpdateTrayTooltip();
            SaveSettings();

            std::wstring okMsg = L"Doğrulama Başarılı!\nnotbas ses motoru mikrofonda canlı olarak aktif edildi ve efektler açıldı.";
            if (res->rawOk) {
                okMsg += L"\n(Tam Mod / RAW akış desteği de aktif — Discord doğrudan desteklenir.)";
            } else {
                okMsg += L"\n\nDiscord ipucu: Efekt duyulmazsa Discord > Ses ve Görüntü > Özel Mod içinde 'Sistem Ses Girişi İşlemeyi Atla' ayarını kapatın ve Ses Alt Sistemi = Standard yapın.";
            }
            if (res->haveCliResult && res->cliMessage.find(L"yeniden başlatın") != std::wstring::npos) {
                okMsg += L"\n\nNot: İlk kurulumda Windows ses koruması güncellendi; efektler hemen gelmezse bilgisayarı 1 kez yeniden başlatın.";
            }
            MessageBoxW(m_hwnd, okMsg.c_str(), APP_TITLE, MB_ICONINFORMATION);
        } else if (res->lastHr == AUDCLNT_E_DEVICE_IN_USE) {
            MessageBoxW(m_hwnd,
                L"notbas ayarları yazıldı, ancak mikrofon şu anda başka bir uygulama tarafından özel olarak kullanılıyor.\n\n"
                L"Discord, tarayıcı veya Windows Ses Ayarları penceresini kapatıp tekrar 'Mikrofona Bağla' butonuna basın.",
                APP_TITLE, MB_ICONWARNING);
        } else {
            MessageBoxW(m_hwnd,
                L"notbas ayarları yazıldı ancak Windows ses motoru henüz devreye almadı.\n\n"
                L"Lütfen şunları kontrol edin:\n"
                L"1) Mikrofonu kullanan uygulamaları (Discord vb.) kapatıp tekrar 'Mikrofona Bağla' deyin.\n"
                L"2) Windows Ayarlar > Sistem > Ses > Mikrofon bölümünde 'Ses geliştirmeleri'nin 'Cihaz Varsayılan Efektleri' olduğundan emin olun.\n"
                L"3) İlk kurulumda Windows koruması değişikliği için bilgisayarı 1 kez yeniden başlatın.",
                APP_TITLE, MB_ICONWARNING);
        }
        delete res;
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    bool IsEngineLive(ULONGLONG withinMs) const {
        return m_pShared && m_pShared->magic == NOTBAS_STATE_MAGIC && m_pShared->last_tick_ms > 0 &&
               (GetTickCount64() - m_pShared->last_tick_ms) < withinMs;
    }

    void ToggleEffects() {
        if (m_busy) return;
        int sel = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
        bool linked = (sel >= 0 && sel < static_cast<int>(m_mics.size())) ? m_mics[sel].linked : false;
        if (!m_isOn && !linked) {
            int ans = MessageBoxW(m_hwnd,
                L"notbas henüz seçili mikrofona bağlanmamış.\nŞimdi tek seferlik bağlama yapılsın mı?",
                APP_TITLE, MB_YESNO | MB_ICONQUESTION);
            if (ans == IDYES) {
                LaunchElevatedAction(L"--install-guid");
                return;
            }
            return;
        }
        m_isOn = !m_isOn;
        if (m_isOn && static_cast<int>(SendMessageW(m_cmbProfiles, CB_GETCURSEL, 0, 0)) == 0 &&
            fabsf(m_sliders[SLD_GAIN].value - 1.0f) < 0.05f && !m_bassOn && !m_delayOn && !m_eqOn && !m_pitchOn && !m_robotOn &&
            m_sliders[SLD_DIST].value <= 1.05f) {
            // If turning ON while completely dry on Passthrough, switch to Derin Bas so user immediately hears effect
            if (m_profiles.size() > 1) {
                SendMessageW(m_cmbProfiles, CB_SETCURSEL, 1, 0);
                ApplyProfile(1);
            }
        }
        SyncStateToShared();
        UpdateTrayTooltip();
        SaveSettings();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void CheckExternalCaptureBypass() {
        int sel = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
        bool linked = (sel >= 0 && sel < static_cast<int>(m_mics.size())) ? m_mics[sel].linked : false;
        if (!linked || sel < 0 || sel >= static_cast<int>(m_mics.size())) {
            m_bypassSuspected = false;
            return;
        }

        if (IsEngineLive(2000)) {
            m_bypassSuspected = false;
            return;
        }

        bool activeExtSession = false;
        IMMDeviceEnumerator* pEnum = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pEnum))) && pEnum) {
            IMMDevice* pDev = nullptr;
            if (SUCCEEDED(pEnum->GetDevice(m_mics[sel].endpointId.c_str(), &pDev)) && pDev) {
                IAudioSessionManager2* pMgr = nullptr;
                if (SUCCEEDED(pDev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&pMgr))) && pMgr) {
                    IAudioSessionEnumerator* pSE = nullptr;
                    if (SUCCEEDED(pMgr->GetSessionEnumerator(&pSE)) && pSE) {
                        int count = 0;
                        pSE->GetCount(&count);
                        DWORD selfPid = GetCurrentProcessId();
                        for (int i = 0; i < count; ++i) {
                            IAudioSessionControl* pSC = nullptr;
                            if (SUCCEEDED(pSE->GetSession(i, &pSC)) && pSC) {
                                AudioSessionState st = AudioSessionStateInactive;
                                if (SUCCEEDED(pSC->GetState(&st)) && st == AudioSessionStateActive) {
                                    IAudioSessionControl2* pSC2 = nullptr;
                                    if (SUCCEEDED(pSC->QueryInterface(IID_PPV_ARGS(&pSC2))) && pSC2) {
                                        DWORD pid = 0;
                                        pSC2->GetProcessId(&pid);
                                        if (pid != 0 && pid != selfPid && pSC2->IsSystemSoundsSession() != S_OK) {
                                            activeExtSession = true;
                                        }
                                        pSC2->Release();
                                    }
                                }
                                pSC->Release();
                            }
                            if (activeExtSession) break;
                        }
                        pSE->Release();
                    }
                    pMgr->Release();
                }
                pDev->Release();
            }
            pEnum->Release();
        }
        m_bypassSuspected = activeExtSession;
    }

    void OnUiTimer() {
        if (!m_pShared) OpenSharedState();
        float newPeak = 0.0f, outPeak = 0.0f;
        if (m_pShared && m_pShared->magic == NOTBAS_STATE_MAGIC) {
            newPeak = m_pShared->current_volume_peak;
            outPeak = m_pShared->output_volume_peak;
            if (m_pShared->effects_enabled != (m_isOn ? 1 : 0)) {
                m_pShared->effects_enabled = m_isOn ? 1 : 0;
            }
        }
        bool changed = (fabsf(newPeak - m_currentPeak) > 0.004f || fabsf(outPeak - m_lastOutPeak) > 0.004f);
        if (changed) {
            m_currentPeak = newPeak;
            m_lastOutPeak = outPeak;
        }
        ++m_statusTick;
        if ((m_statusTick % 45) == 0) {
            bool prevBypass = m_bypassSuspected;
            CheckExternalCaptureBypass();
            if (prevBypass != m_bypassSuspected) changed = true;
        }
        if (changed || m_busy || (m_statusTick % 20) == 0) {
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }

    std::wstring KeyNameFromVk(UINT vk) {
        if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
        wchar_t name[64]{};
        UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        if (GetKeyNameTextW(static_cast<LONG>(sc << 16), name, 64) > 0) return name;
        return L"VK_" + std::to_wstring(vk);
    }

    void ApplyHotkey() {
        UnregisterHotKey(m_hwnd, HOTKEY_ID);
        RegisterHotKey(m_hwnd, HOTKEY_ID, MOD_NOREPEAT, m_hotkeyVk);
    }

    void SyncStateToShared() {
        NotBasSharedState* target = m_pShared ? m_pShared : &m_fallbackState;
        target->magic = NOTBAS_STATE_MAGIC;
        target->version = NOTBAS_STATE_VERSION;
        target->gain = m_sliders[SLD_GAIN].value;
        target->bass_boost_enabled = m_bassOn ? 1 : 0;
        target->bass_boost_db = m_sliders[SLD_BASS].value;
        target->distortion = m_sliders[SLD_DIST].value;
        target->clipping = m_sliders[SLD_CLIP].value;
        target->limiter_enabled = m_limiterOn ? 1 : 0;
        target->limiter_threshold = m_sliders[SLD_LIMITER].value;
        target->noise_gate_enabled = m_gateOn ? 1 : 0;
        target->noise_gate_threshold = m_sliders[SLD_GATE].value;
        target->delay_enabled = m_delayOn ? 1 : 0;
        target->delay_time = m_sliders[SLD_DELAY_TIME].value;
        target->delay_feedback = m_sliders[SLD_DELAY_FB].value;
        target->eq_enabled = m_eqOn ? 1 : 0;
        target->pitch_enabled = m_pitchOn ? 1 : 0;
        target->pitch_semitones = m_sliders[SLD_PITCH].value;
        target->robot_enabled = m_robotOn ? 1 : 0;
        target->robot_hz = m_sliders[SLD_ROBOT].value;
        target->effects_enabled = m_isOn ? 1 : 0;
    }

    EffectProfile CaptureCurrentProfile(const std::wstring& name) const {
        EffectProfile ep;
        ep.name = name;
        ep.isBuiltin = false;
        ep.gain = m_sliders[SLD_GAIN].value;
        ep.bass = m_bassOn;
        ep.bassDb = m_sliders[SLD_BASS].value;
        ep.distortion = m_sliders[SLD_DIST].value;
        ep.clipping = m_sliders[SLD_CLIP].value;
        ep.limiter = m_limiterOn;
        ep.limiterThresh = m_sliders[SLD_LIMITER].value;
        ep.gate = m_gateOn;
        ep.gateThresh = m_sliders[SLD_GATE].value;
        ep.delay = m_delayOn;
        ep.delayTime = m_sliders[SLD_DELAY_TIME].value;
        ep.delayFb = m_sliders[SLD_DELAY_FB].value;
        ep.eq = m_eqOn;
        ep.pitch = m_pitchOn;
        ep.pitchSemi = m_sliders[SLD_PITCH].value;
        ep.robot = m_robotOn;
        ep.robotHz = m_sliders[SLD_ROBOT].value;
        return ep;
    }

    void ApplyProfile(int index) {
        if (index < 0 || index >= static_cast<int>(m_profiles.size())) return;
        const auto& p = m_profiles[index];
        m_sliders[SLD_GAIN].value       = p.gain;
        m_bassOn                        = p.bass;
        m_sliders[SLD_BASS].value       = p.bassDb;
        m_sliders[SLD_DIST].value       = p.distortion;
        m_sliders[SLD_CLIP].value       = p.clipping;
        m_limiterOn                     = p.limiter;
        m_sliders[SLD_LIMITER].value    = p.limiterThresh;
        m_gateOn                        = p.gate;
        m_sliders[SLD_GATE].value       = p.gateThresh;
        m_delayOn                       = p.delay;
        m_sliders[SLD_DELAY_TIME].value = p.delayTime;
        m_sliders[SLD_DELAY_FB].value   = p.delayFb;
        m_eqOn                          = p.eq;
        m_pitchOn                       = p.pitch;
        m_sliders[SLD_PITCH].value      = p.pitchSemi;
        m_robotOn                       = p.robot;
        m_sliders[SLD_ROBOT].value      = p.robotHz;
        SyncStateToShared();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void InitBuiltinProfiles() {
        auto mk = [](const wchar_t* name, float gain, float dist, float clip, bool lim, float limT, bool delay, float dt, float dfb,
                     bool gate, float gt, bool eq, bool bass, float bdb,
                     bool pitch = false, float semi = 0.0f, bool robot = false, float rhz = 50.0f) {
            EffectProfile p;
            p.name = name; p.isBuiltin = true;
            p.gain = gain; p.distortion = dist; p.clipping = clip;
            p.limiter = lim; p.limiterThresh = limT;
            p.delay = delay; p.delayTime = dt; p.delayFb = dfb;
            p.gate = gate; p.gateThresh = gt;
            p.eq = eq; p.bass = bass; p.bassDb = bdb;
            p.pitch = pitch; p.pitchSemi = semi; p.robot = robot; p.robotHz = rhz;
            return p;
        };
        // The first seven keep their v2 order so saved indices keep pointing at the same modes.
        m_profiles = {
            mk(L"Temiz Ses (Passthrough)",  1.0f,  1.0f, 1.00f, false, 0.80f, false, 0.30f, 0.50f, false, 0.005f, false, false, 0.0f),
            mk(L"Derin Bas (Bass Boost)",   2.5f,  1.0f, 1.00f, true,  0.95f, false, 0.30f, 0.50f, false, 0.005f, false, true,  18.0f),
            mk(L"Ses Arttırma (Boost)",     5.0f,  1.0f, 1.00f, true,  0.95f, false, 0.30f, 0.50f, false, 0.005f, false, true,  8.0f),
            mk(L"Kızarmış Mikrofon",       10.0f, 30.0f, 0.35f, true,  0.80f, false, 0.30f, 0.50f, false, 0.005f, false, false, 0.0f),
            mk(L"Cinnet Modu (Earrape)",   40.0f, 85.0f, 0.05f, false, 0.80f, false, 0.30f, 0.50f, false, 0.005f, false, true,  15.0f),
            mk(L"Telsiz / Polis Efekti",    3.0f,  8.0f, 0.60f, true,  0.85f, true,  0.22f, 0.35f, false, 0.005f, true,  false, 0.0f),
            mk(L"Yankılı Stüdyo",           1.8f,  1.0f, 1.00f, true,  0.95f, true,  0.25f, 0.45f, false, 0.005f, false, false, 0.0f),
            mk(L"Dev Sesi (Kalın Ses)",     1.6f,  1.0f, 1.00f, true,  0.95f, false, 0.30f, 0.50f, true,  0.006f, false, true,  9.0f,  true, -5.0f),
            mk(L"Sincap Sesi (İnce Ses)",   1.4f,  1.0f, 1.00f, true,  0.95f, false, 0.30f, 0.50f, true,  0.006f, false, false, 0.0f,  true,  7.0f),
            mk(L"Robot Ses",                1.8f,  2.0f, 1.00f, true,  0.90f, true,  0.06f, 0.25f, true,  0.006f, false, false, 0.0f,  false, 0.0f, true, 55.0f),
            mk(L"Şeytan Modu",              2.2f,  6.0f, 0.80f, true,  0.90f, true,  0.12f, 0.25f, true,  0.006f, false, true,  12.0f, true, -9.0f)
        };
    }

    void RefreshProfilesCombo() {
        SendMessageW(m_cmbProfiles, CB_RESETCONTENT, 0, 0);
        for (const auto& p : m_profiles) {
            SendMessageW(m_cmbProfiles, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p.name.c_str()));
        }
        int sel = (m_savedProfileIdx >= 0 && m_savedProfileIdx < static_cast<int>(m_profiles.size())) ? m_savedProfileIdx : 1;
        SendMessageW(m_cmbProfiles, CB_SETCURSEL, sel, 0);
    }

    void RestoreSavedActiveState() {
        int selProf = static_cast<int>(SendMessageW(m_cmbProfiles, CB_GETCURSEL, 0, 0));
        if (m_hasSavedLiveValues) {
            m_sliders[SLD_GAIN].value       = m_savedLive.gain;
            m_bassOn                        = (m_savedLive.bass_boost_enabled != 0);
            m_sliders[SLD_BASS].value       = m_savedLive.bass_boost_db;
            m_sliders[SLD_DIST].value       = m_savedLive.distortion;
            m_sliders[SLD_CLIP].value       = m_savedLive.clipping;
            m_limiterOn                     = (m_savedLive.limiter_enabled != 0);
            m_sliders[SLD_LIMITER].value    = m_savedLive.limiter_threshold;
            m_gateOn                        = (m_savedLive.noise_gate_enabled != 0);
            m_sliders[SLD_GATE].value       = m_savedLive.noise_gate_threshold;
            m_delayOn                       = (m_savedLive.delay_enabled != 0);
            m_sliders[SLD_DELAY_TIME].value = m_savedLive.delay_time;
            m_sliders[SLD_DELAY_FB].value   = m_savedLive.delay_feedback;
            m_eqOn                          = (m_savedLive.eq_enabled != 0);
            m_pitchOn                       = (m_savedLive.pitch_enabled != 0);
            m_sliders[SLD_PITCH].value      = m_savedLive.pitch_semitones;
            m_robotOn                       = (m_savedLive.robot_enabled != 0);
            m_sliders[SLD_ROBOT].value      = m_savedLive.robot_hz;
        } else if (selProf >= 0 && selProf < static_cast<int>(m_profiles.size())) {
            ApplyProfile(selProf);
        }

        int micSel = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
        bool linked = (micSel >= 0 && micSel < static_cast<int>(m_mics.size())) ? m_mics[micSel].linked : false;
        m_isOn = (linked && m_savedFxEnabled);
        SyncStateToShared();
        UpdateTrayTooltip();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void SaveCurrentAsProfile() {
        wchar_t nameBuf[128]{};
        GetWindowTextW(m_edtProfileName, nameBuf, 128);
        std::wstring name(nameBuf);
        if (name.empty()) return;
        for (const auto& p : m_profiles) {
            if (p.isBuiltin && EqualsIgnoreCase(p.name, name)) {
                MessageBoxW(m_hwnd, L"Hazır modların üzerine yazılamaz.", APP_TITLE, MB_ICONWARNING);
                return;
            }
        }
        EffectProfile ep = CaptureCurrentProfile(name);

        int idx = -1;
        for (size_t i = 0; i < m_profiles.size(); ++i) {
            if (!m_profiles[i].isBuiltin && EqualsIgnoreCase(m_profiles[i].name, name)) {
                m_profiles[i] = ep; idx = static_cast<int>(i); break;
            }
        }
        if (idx < 0) {
            m_profiles.push_back(ep);
            idx = static_cast<int>(m_profiles.size() - 1);
        }
        m_savedProfileIdx = idx;
        SaveSettings();
        RefreshProfilesCombo();
        SendMessageW(m_cmbProfiles, CB_SETCURSEL, idx, 0);
    }

    void DeleteSelectedProfile() {
        int sel = static_cast<int>(SendMessageW(m_cmbProfiles, CB_GETCURSEL, 0, 0));
        if (sel < 0 || sel >= static_cast<int>(m_profiles.size())) return;
        if (m_profiles[sel].isBuiltin) {
            MessageBoxW(m_hwnd, L"Hazır modlar silinemez.", APP_TITLE, MB_ICONWARNING);
            return;
        }
        m_profiles.erase(m_profiles.begin() + sel);
        m_savedProfileIdx = 1;
        RefreshProfilesCombo();
        ApplyProfile(1);
        SaveSettings();
    }

    void SaveSettings() {
        std::wstring ini = GetIniPath();
        EnsureUtf16IniHeader(ini);
        WritePrivateProfileStringW(L"General", L"HotkeyVk", std::to_wstring(m_hotkeyVk).c_str(), ini.c_str());
        WritePrivateProfileStringW(L"General", L"EffectsEnabled", m_isOn ? L"1" : L"0", ini.c_str());

        int selProf = static_cast<int>(SendMessageW(m_cmbProfiles, CB_GETCURSEL, 0, 0));
        if (selProf >= 0 && selProf < static_cast<int>(m_profiles.size())) {
            WritePrivateProfileStringW(L"General", L"ActiveProfileIdx", std::to_wstring(selProf).c_str(), ini.c_str());
            WritePrivateProfileStringW(L"General", L"ActiveProfileName", m_profiles[selProf].name.c_str(), ini.c_str());
        }
        int selMic = static_cast<int>(SendMessageW(m_cmbMics, CB_GETCURSEL, 0, 0));
        if (selMic >= 0 && selMic < static_cast<int>(m_mics.size())) {
            WritePrivateProfileStringW(L"General", L"SelectedMicGuid", m_mics[selMic].guid.c_str(), ini.c_str());
        }
        WritePrivateProfileStringW(L"General", L"CheckUpdates", m_checkUpdates ? L"1" : L"0", ini.c_str());
        WritePrivateProfileStringW(L"General", L"ActiveState", SerializeProfile(CaptureCurrentProfile(L"")).c_str(), ini.c_str());

        int count = 0;
        for (const auto& p : m_profiles) {
            if (p.isBuiltin) continue;
            std::wstring sec = L"Profile_" + std::to_wstring(count++);
            WritePrivateProfileStringW(sec.c_str(), L"Name", p.name.c_str(), ini.c_str());
            WritePrivateProfileStringW(sec.c_str(), L"Data", SerializeProfile(p).c_str(), ini.c_str());
        }
        // Drop sections of deleted profiles so they do not linger in the file.
        for (int i = count; i < count + 16; ++i) {
            WritePrivateProfileStringW((L"Profile_" + std::to_wstring(i)).c_str(), nullptr, nullptr, ini.c_str());
        }
        WritePrivateProfileStringW(L"General", L"UserProfileCount", std::to_wstring(count).c_str(), ini.c_str());
    }

    void LoadUserProfilesAndSettings() {
        std::wstring ini = GetIniPath();
        if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
            std::wstring oldIni = GetOldNotModIniPath();
            if (GetFileAttributesW(oldIni.c_str()) != INVALID_FILE_ATTRIBUTES) {
                CopyFileW(oldIni.c_str(), ini.c_str(), FALSE);
            }
        }
        m_hotkeyVk = GetPrivateProfileIntW(L"General", L"HotkeyVk", VK_F6, ini.c_str());
        m_savedFxEnabled = (GetPrivateProfileIntW(L"General", L"EffectsEnabled", 1, ini.c_str()) != 0);
        m_savedProfileIdx = GetPrivateProfileIntW(L"General", L"ActiveProfileIdx", 1, ini.c_str());

        wchar_t micGuidBuf[128]{};
        GetPrivateProfileStringW(L"General", L"SelectedMicGuid", L"", micGuidBuf, 128, ini.c_str());
        m_savedMicGuid = micGuidBuf;

        m_checkUpdates = (GetPrivateProfileIntW(L"General", L"CheckUpdates", 1, ini.c_str()) != 0);
        wchar_t profNameBuf[128]{};
        GetPrivateProfileStringW(L"General", L"ActiveProfileName", L"", profNameBuf, 128, ini.c_str());

        wchar_t activeBuf[320]{};
        GetPrivateProfileStringW(L"General", L"ActiveState", L"", activeBuf, 320, ini.c_str());
        if (activeBuf[0]) {
            EffectProfile live;
            if (ParseProfile(activeBuf, live)) {
                InitDefaultNotBasState(&m_savedLive);
                m_savedLive.gain = live.gain;
                m_savedLive.distortion = live.distortion;
                m_savedLive.clipping = live.clipping;
                m_savedLive.limiter_enabled = live.limiter ? 1 : 0;
                m_savedLive.limiter_threshold = live.limiterThresh;
                m_savedLive.delay_enabled = live.delay ? 1 : 0;
                m_savedLive.delay_time = live.delayTime;
                m_savedLive.delay_feedback = live.delayFb;
                m_savedLive.noise_gate_enabled = live.gate ? 1 : 0;
                m_savedLive.noise_gate_threshold = live.gateThresh;
                m_savedLive.eq_enabled = live.eq ? 1 : 0;
                m_savedLive.bass_boost_enabled = live.bass ? 1 : 0;
                m_savedLive.bass_boost_db = live.bassDb;
                m_savedLive.pitch_enabled = live.pitch ? 1 : 0;
                m_savedLive.pitch_semitones = live.pitchSemi;
                m_savedLive.robot_enabled = live.robot ? 1 : 0;
                m_savedLive.robot_hz = live.robotHz;
                m_hasSavedLiveValues = true;
            }
        }

        int count = GetPrivateProfileIntW(L"General", L"UserProfileCount", 0, ini.c_str());
        for (int i = 0; i < count && i < 64; ++i) {
            std::wstring sec = L"Profile_" + std::to_wstring(i);
            wchar_t nameBuf[128]{}, dataBuf[320]{};
            GetPrivateProfileStringW(sec.c_str(), L"Name", L"", nameBuf, 128, ini.c_str());
            GetPrivateProfileStringW(sec.c_str(), L"Data", L"", dataBuf, 320, ini.c_str());
            if (!nameBuf[0] || !dataBuf[0]) continue;
            EffectProfile ep;
            ep.name = nameBuf;
            ep.isBuiltin = false;
            if (ParseProfile(dataBuf, ep)) {
                // A user profile named like a new built-in mode would be unselectable/unsaveable: rename it.
                for (const auto& b : m_profiles) {
                    if (b.isBuiltin && EqualsIgnoreCase(b.name, ep.name)) { ep.name += L" (Benim)"; break; }
                }
                m_profiles.push_back(ep);
            }
        }

        // Prefer the saved profile *name*: indices of user profiles shift when built-in modes are added.
        if (profNameBuf[0]) {
            for (size_t i = 0; i < m_profiles.size(); ++i) {
                if (EqualsIgnoreCase(m_profiles[i].name, profNameBuf)) { m_savedProfileIdx = static_cast<int>(i); break; }
            }
        } else if (m_savedProfileIdx >= V2_BUILTIN_COUNT) {
            // v2 settings file: user profiles started right after the 7 original modes.
            m_savedProfileIdx += static_cast<int>(BuiltinCount()) - V2_BUILTIN_COUNT;
        }
    }

    static constexpr int V2_BUILTIN_COUNT = 7;
    size_t BuiltinCount() const {
        size_t n = 0;
        for (const auto& p : m_profiles) if (p.isBuiltin) ++n;
        return n;
    }

    void OpenSharedState() {
        if (m_pShared) return;
        m_hStateFile = CreateFileW(NOTBAS_STATE_FILE, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (m_hStateFile == INVALID_HANDLE_VALUE) return;
        m_hMap = CreateFileMappingW(m_hStateFile, nullptr, PAGE_READWRITE, 0, sizeof(NotBasSharedState), nullptr);
        if (m_hMap) {
            m_pShared = static_cast<NotBasSharedState*>(MapViewOfFile(m_hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(NotBasSharedState)));
            if (m_pShared && m_pShared->magic != NOTBAS_STATE_MAGIC) {
                InitDefaultNotBasState(m_pShared);
            } else if (m_pShared && m_pShared->version < NOTBAS_STATE_VERSION) {
                // Upgrade a v2 state file in place: keep telemetry, initialise the appended v3 fields.
                m_pShared->pitch_enabled = 0;
                m_pShared->pitch_semitones = 0.0f;
                m_pShared->robot_enabled = 0;
                m_pShared->robot_hz = 50.0f;
                m_pShared->version = NOTBAS_STATE_VERSION;
            }
        }
    }

    void CloseSharedState() {
        if (m_pShared) { UnmapViewOfFile(m_pShared); m_pShared = nullptr; }
        if (m_hMap) { CloseHandle(m_hMap); m_hMap = nullptr; }
        if (m_hStateFile != INVALID_HANDLE_VALUE) { CloseHandle(m_hStateFile); m_hStateFile = INVALID_HANDLE_VALUE; }
    }

private:
    HINSTANCE m_hInst = nullptr;
    HWND m_hwnd = nullptr;
    ULONG_PTR m_gdipToken = 0;
    HBRUSH m_hEditBgBrush = nullptr;
    HBRUSH m_hComboBgBrush = nullptr;
    HFONT m_hFontCtrl = nullptr;
    HICON m_hTrayIcon = nullptr;
    HICON m_hSmallIcon = nullptr;
    Gdiplus::Image* m_pLogoImg = nullptr;
    bool m_trayAdded = false;
    bool m_shownTrayHint = false;
    bool m_forceExit = false;

    HWND m_cmbMics = nullptr, m_cmbProfiles = nullptr, m_edtProfileName = nullptr;

    std::vector<UiButton> m_buttons;
    std::vector<UiToggle> m_toggles;
    std::vector<UiSlider> m_sliders;

    WidgetAction m_hoverAction = ACT_NONE;
    SliderId m_hoverSlider = SLD_NONE;
    SliderId m_draggingSlider = SLD_NONE;

    HANDLE m_hStateFile = INVALID_HANDLE_VALUE;
    HANDLE m_hMap = nullptr;
    NotBasSharedState* m_pShared = nullptr;
    NotBasSharedState m_fallbackState{};

    std::vector<MicDeviceInfo> m_mics;
    std::vector<EffectProfile> m_profiles;
    std::wstring m_savedMicGuid;
    int m_savedProfileIdx = 1;
    bool m_savedFxEnabled = true;
    NotBasSharedState m_savedLive{};
    bool m_hasSavedLiveValues = false;

    bool m_isOn = false;
    bool m_showHelp = false;
    bool m_waitingHotkey = false;
    bool m_bypassSuspected = false;
    bool m_busy = false;
    ULONGLONG m_busyStart = 0;
    std::wstring m_busyTitle;
    std::wstring m_updateTag;
    bool m_checkUpdates = true;
    float m_scale = 1.0f;
    bool m_pitchOn = false;
    bool m_robotOn = false;
    UINT m_hotkeyVk = VK_F6;
    float m_currentPeak = 0.0f;
    float m_lastOutPeak = 0.0f;
    int m_statusTick = 0;

    bool m_bassOn = false;
    bool m_limiterOn = false;
    bool m_gateOn = false;
    bool m_delayOn = false;
    bool m_eqOn = false;
};

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    bool startMinimized = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        std::wstring cmd = argv[1];
        bool quiet = false;
        std::wstring nonce;
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--quiet") == 0) quiet = true;
            if (_wcsicmp(argv[i], L"--tray") == 0 || _wcsicmp(argv[i], L"--minimized") == 0) startMinimized = true;
            if (_wcsicmp(argv[i], L"--nonce") == 0 && i + 1 < argc) nonce = argv[i + 1];
        }
        auto finishCli = [&](int rc, const std::wstring& msg) {
            if (!nonce.empty()) WriteResultFile(nonce, rc, msg);
            if (!quiet) MessageBoxW(nullptr, msg.c_str(), APP_TITLE, rc == 0 ? MB_ICONINFORMATION : MB_ICONERROR);
            LocalFree(argv);
            CoUninitialize();
            return rc;
        };
        if (cmd == L"--install-guid" && argc >= 3) {
            std::wstring msg;
            int rc = RunInstallCli(argv[2], msg);
            return finishCli(rc, msg);
        }
        if (cmd == L"--uninstall-guid" && argc >= 3) {
            std::wstring msg;
            int rc = RunUninstallCli(argv[2], msg);
            return finishCli(rc, msg);
        }
        if (cmd == L"--install-all") {
            std::wstring msg;
            int rc = RunInstallAllCli(msg);
            return finishCli(rc, msg);
        }
        if (cmd == L"--uninstall-all") {
            std::wstring msg;
            int rc = RunUninstallAllCli(msg);
            return finishCli(rc, msg);
        }
        if (cmd == L"--probe-guid" && argc >= 3) {
            // Diagnostics: 1 = engine active on normal streams, 2 = on RAW streams, 4 = mic busy (exclusive use)
            bool n = false, r = false;
            HRESULT hr = S_OK;
            ProbeEngineOnGuid(argv[2], n, r, hr);
            LocalFree(argv);
            CoUninitialize();
            return (n ? 1 : 0) | (r ? 2 : 0) | (hr == AUDCLNT_E_DEVICE_IN_USE ? 4 : 0);
        }
        if (cmd == L"--version") {
            LocalFree(argv);
            CoUninitialize();
            return NOTBAS_ENGINE_VERSION;
        }
    }
    if (argv) LocalFree(argv);

    HANDLE hMutex = CreateMutexW(nullptr, FALSE, L"Local\\NotBasV2SingleInstanceMutex");
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hExisting = FindWindowW(WND_CLASS_NAME, nullptr);
        if (hExisting) {
            PostMessageW(hExisting, WM_NOTBAS_SHOW, 0, 0);
        }
        CloseHandle(hMutex);
        CoUninitialize();
        return 0;
    }

    NotBasModernApp app;
    int rc = 1;
    if (app.Init(hInst, startMinimized)) {
        rc = app.Run();
    }

    if (hMutex) CloseHandle(hMutex);
    CoUninitialize();
    return rc;
}
