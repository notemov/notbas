#define INITGUID
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <objbase.h>
#include <unknwn.h>
#include <strsafe.h>
#include <math.h>
#include <string.h>
#include <new>

#include <audioenginebaseapo.h>
#include <audioengineextensionapo.h>
#include <baseaudioprocessingobject.h>
#include <xmmintrin.h>
#include <pmmintrin.h>
#include "shared_state.h"
#include "notbas_dsp.h"

#pragma comment(lib, "audiobaseprocessingobject.lib")
#pragma comment(lib, "audiomediatypecrt.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "uuid.lib")

namespace {

HMODULE g_hModule = nullptr;
volatile LONG g_cModuleRef = 0;

static constexpr UINT32 MAX_CHANNELS = notbas::DSP_MAX_CHANNELS;

// Flush-to-zero / denormals-are-zero for the audio thread: IIR filter tails decaying into
// denormal range can otherwise cost 100x CPU inside audiodg.exe. Restores MXCSR on scope exit.
class ScopedDenormalGuard {
public:
    ScopedDenormalGuard() : m_saved(_mm_getcsr()) { _mm_setcsr(m_saved | 0x8040); }
    ~ScopedDenormalGuard() { _mm_setcsr(m_saved); }
private:
    unsigned int m_saved;
};

LONGLONG QpcFrequency() {
    static LONGLONG s_freq = 0;
    if (s_freq == 0) {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        s_freq = f.QuadPart ? f.QuadPart : 1;
    }
    return s_freq;
}

class CNotBasAPO final :
    public CBaseAudioProcessingObject,
    public IAudioSystemEffects3
{
private:
    // Inner non-delegating IUnknown so COM hosts (e.g. audiodg.exe) can aggregate CNotBasAPO.
    class CNondelegatingUnknown final : public IUnknown {
    public:
        explicit CNondelegatingUnknown(CNotBasAPO* pOwner) : m_pOwner(pOwner) {}

        STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
            return m_pOwner->NondelegatingQueryInterface(riid, ppv);
        }
        STDMETHOD_(ULONG, AddRef)() override {
            return m_pOwner->NondelegatingAddRef();
        }
        STDMETHOD_(ULONG, Release)() override {
            return m_pOwner->NondelegatingRelease();
        }

    private:
        CNotBasAPO* m_pOwner;
    };

public:
    explicit CNotBasAPO(IUnknown* pUnkOuter = nullptr)
        : CBaseAudioProcessingObject(&sm_RegProperties.m_Properties),
          m_innerUnknown(this),
          m_pUnkOuter(pUnkOuter ? pUnkOuter : static_cast<IUnknown*>(&m_innerUnknown))
    {
        InterlockedIncrement(&g_cModuleRef);
        QpcFrequency();
        OpenSharedMemory();
        if (m_pShared && m_bSharedWritable) {
            InterlockedIncrement(&m_pShared->apo_instances);
        }
    }

    ~CNotBasAPO() override {
        if (m_pShared && m_bSharedWritable) {
            InterlockedDecrement(&m_pShared->apo_instances);
        }
        m_dsp.Release();
        CloseSharedMemory();
        InterlockedDecrement(&g_cModuleRef);
    }

    HRESULT NondelegatingQueryInterface(REFIID riid, void** ppv) {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;

        if (IsEqualIID(riid, IID_IUnknown)) {
            *ppv = static_cast<IUnknown*>(&m_innerUnknown);
            NondelegatingAddRef();
            return S_OK;
        }
        if (IsEqualIID(riid, __uuidof(IAudioProcessingObject))) {
            *ppv = static_cast<IAudioProcessingObject*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectRT))) {
            *ppv = static_cast<IAudioProcessingObjectRT*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectConfiguration))) {
            *ppv = static_cast<IAudioProcessingObjectConfiguration*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects))) {
            *ppv = static_cast<IAudioSystemEffects*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects2))) {
            *ppv = static_cast<IAudioSystemEffects2*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects3))) {
            *ppv = static_cast<IAudioSystemEffects3*>(this);
        } else {
            return E_NOINTERFACE;
        }
        reinterpret_cast<IUnknown*>(*ppv)->AddRef();
        return S_OK;
    }

    ULONG NondelegatingAddRef() {
        return static_cast<ULONG>(InterlockedIncrement(&m_cRef));
    }

    ULONG NondelegatingRelease() {
        LONG c = InterlockedDecrement(&m_cRef);
        if (c == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(c);
    }

    STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
        return m_pUnkOuter->QueryInterface(riid, ppv);
    }

    STDMETHOD_(ULONG, AddRef)() override {
        return m_pUnkOuter->AddRef();
    }

    STDMETHOD_(ULONG, Release)() override {
        return m_pUnkOuter->Release();
    }

    STDMETHOD(Initialize)(UINT32 cbDataSize, BYTE* pbyData) override {
        if (m_bIsInitialized) return APOERR_ALREADY_INITIALIZED;
        if (!pbyData || cbDataSize < sizeof(APOInitBaseStruct)) return E_INVALIDARG;

        APOInitBaseStruct* pBase = reinterpret_cast<APOInitBaseStruct*>(pbyData);
        if (!IsEqualCLSID(pBase->clsid, CLSID_NotBasAPO)) return APOERR_INVALID_APO_CLSID;
        if (pBase->cbSize < sizeof(APOInitBaseStruct) || pBase->cbSize > cbDataSize) return E_INVALIDARG;

        HRESULT hr = ValidateInitializeParameters(cbDataSize, pbyData, CLSID_NotBasAPO, pBase->cbSize);
        if (FAILED(hr)) {
            hr = S_OK;
        }
        if (SUCCEEDED(hr)) {
            m_bIsInitialized = true;
        }
        if (m_pShared && m_bSharedWritable) {
            m_pShared->last_init_hr = hr;
        }
        return hr;
    }

    STDMETHOD(IsInputFormatSupported)(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedInputFormat,
        IAudioMediaType** ppSupportedInputFormat) override
    {
        return NegotiateFloatFormat(pOppositeFormat, pRequestedInputFormat, ppSupportedInputFormat);
    }

    STDMETHOD(IsOutputFormatSupported)(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedOutputFormat,
        IAudioMediaType** ppSupportedOutputFormat) override
    {
        return NegotiateFloatFormat(pOppositeFormat, pRequestedOutputFormat, ppSupportedOutputFormat);
    }

    STDMETHOD(Reset)(void) override {
        m_dsp.ResetState();
        m_smoothedInPeak = 0.0f;
        return CBaseAudioProcessingObject::Reset();
    }

    STDMETHOD(GetLatency)(HNSTIME* pTime) override {
        if (!pTime) return E_POINTER;
        *pTime = 0;
        return S_OK;
    }

    STDMETHOD(LockForProcess)(
        UINT32 u32NumInputConnections,
        APO_CONNECTION_DESCRIPTOR** ppInputConnections,
        UINT32 u32NumOutputConnections,
        APO_CONNECTION_DESCRIPTOR** ppOutputConnections) override
    {
        HRESULT hr = CBaseAudioProcessingObject::LockForProcess(
            u32NumInputConnections, ppInputConnections,
            u32NumOutputConnections, ppOutputConnections);
        if (FAILED(hr)) return hr;

        m_sampleRate = 48000.0f;
        m_channels = 1;
        if (ppInputConnections && ppInputConnections[0] && ppInputConnections[0]->pFormat) {
            UNCOMPRESSEDAUDIOFORMAT fmt{};
            if (SUCCEEDED(ppInputConnections[0]->pFormat->GetUncompressedAudioFormat(&fmt))) {
                if (fmt.fFramesPerSecond >= 8000.0f) m_sampleRate = fmt.fFramesPerSecond;
                if (fmt.dwSamplesPerFrame >= 1) m_channels = fmt.dwSamplesPerFrame;
            }
        }

        // Allocation happens here (non-real-time); APOProcess never allocates.
        m_dsp.Prepare(m_sampleRate, m_channels);
        m_smoothedInPeak = 0.0f;
        m_loadSm = 0.0f;

        if (m_pShared && m_bSharedWritable) {
            m_pShared->active_sample_rate = static_cast<UINT32>(m_sampleRate);
            m_pShared->active_channels = m_channels;
            m_pShared->engine_version = NOTBAS_ENGINE_VERSION;
        }
        return S_OK;
    }

    STDMETHOD(UnlockForProcess)(void) override {
        m_dsp.Release();
        return CBaseAudioProcessingObject::UnlockForProcess();
    }

    // IAudioSystemEffects2
    STDMETHOD(GetEffectsList)(
        _Outptr_result_buffer_maybenull_(*pcEffects) LPGUID* ppEffectsIds,
        _Out_ UINT* pcEffects,
        _In_ HANDLE /*Event*/) override
    {
        if (!ppEffectsIds || !pcEffects) return E_POINTER;
        GUID* list = static_cast<GUID*>(CoTaskMemAlloc(sizeof(GUID)));
        if (!list) {
            *ppEffectsIds = nullptr;
            *pcEffects = 0;
            return E_OUTOFMEMORY;
        }
        list[0] = CLSID_NotBasAPO;
        *ppEffectsIds = list;
        *pcEffects = 1;
        return S_OK;
    }

    // IAudioSystemEffects3
    STDMETHOD(GetControllableSystemEffectsList)(
        _Outptr_result_buffer_maybenull_(*numEffects) AUDIO_SYSTEMEFFECT** effects,
        _Out_ UINT* numEffects,
        _In_opt_ HANDLE /*event*/) override
    {
        if (!effects || !numEffects) return E_POINTER;
        AUDIO_SYSTEMEFFECT* list = static_cast<AUDIO_SYSTEMEFFECT*>(CoTaskMemAlloc(sizeof(AUDIO_SYSTEMEFFECT)));
        if (!list) {
            *effects = nullptr;
            *numEffects = 0;
            return E_OUTOFMEMORY;
        }
        list[0].id = CLSID_NotBasAPO;
        list[0].canSetState = TRUE;
        list[0].state = AUDIO_SYSTEMEFFECT_STATE_ON;
        *effects = list;
        *numEffects = 1;
        return S_OK;
    }

    STDMETHOD(SetAudioSystemEffectState)(
        GUID /*effectId*/,
        AUDIO_SYSTEMEFFECT_STATE /*state*/) override
    {
        return S_OK;
    }

    // IAudioProcessingObjectRT
    STDMETHOD_(void, APOProcess)(
        UINT32 u32NumInputConnections,
        APO_CONNECTION_PROPERTY** ppInputConnections,
        UINT32 u32NumOutputConnections,
        APO_CONNECTION_PROPERTY** ppOutputConnections) override
    {
        if (u32NumInputConnections < 1 || u32NumOutputConnections < 1 ||
            !ppInputConnections || !ppOutputConnections ||
            !ppInputConnections[0] || !ppOutputConnections[0]) {
            return;
        }

        APO_CONNECTION_PROPERTY* pIn  = ppInputConnections[0];
        APO_CONNECTION_PROPERTY* pOut = ppOutputConnections[0];
        const UINT32 frames = pIn->u32ValidFrameCount;
        const UINT32 channels = m_channels > 0 ? m_channels : 1;
        const size_t totalSamples = static_cast<size_t>(frames) * channels;

        if (!m_pShared) {
            ULONGLONG now = GetTickCount64();
            if (now - m_lastMapRetryMs >= 1000) {
                m_lastMapRetryMs = now;
                OpenSharedMemory();
            }
        }

        const bool inSilent = (pIn->u32BufferFlags == BUFFER_SILENT) || (pIn->u32BufferFlags == BUFFER_INVALID);
        const float* inBuf  = reinterpret_cast<const float*>(pIn->pBuffer);
        float*       outBuf = reinterpret_cast<float*>(pOut->pBuffer);

        if (!outBuf || frames == 0) {
            pOut->u32ValidFrameCount = frames;
            pOut->u32BufferFlags = pIn->u32BufferFlags;
            return;
        }

        ScopedDenormalGuard denormGuard;
        LARGE_INTEGER t0{};
        QueryPerformanceCounter(&t0);

        const notbas::DspParams params = notbas::ReadDspParams(m_pShared);
        const bool writable = (m_pShared && m_bSharedWritable);
        if (writable && m_pShared->magic == NOTBAS_STATE_MAGIC) {
            InterlockedIncrement64(&m_pShared->apo_heartbeat);
            m_pShared->last_tick_ms = GetTickCount64();
            m_pShared->active_sample_rate = static_cast<UINT32>(m_sampleRate);
            m_pShared->active_channels = channels;
            m_pShared->engine_version = NOTBAS_ENGINE_VERSION;
            m_pShared->processed_frames = m_pShared->processed_frames + frames;
        }

        const bool dspActive = params.fxOn || m_dsp.IsActive();

        if (inSilent || !inBuf) {
            m_smoothedInPeak *= 0.7f;
            if (writable) m_pShared->current_volume_peak = m_smoothedInPeak;

            // Only the delay line (echo tail) produces sound from silence.
            if (!dspActive || !params.delayOn) {
                if (inBuf != outBuf) {
                    memset(outBuf, 0, totalSamples * sizeof(float));
                }
                pOut->u32ValidFrameCount = frames;
                pOut->u32BufferFlags = BUFFER_SILENT;
                if (writable) {
                    m_pShared->output_volume_peak = 0.0f;
                    PublishLoad(t0, frames);
                }
                return;
            }
            memset(outBuf, 0, totalSamples * sizeof(float));
        } else {
            // Copy (or sanitize in place) and meter the input.
            float rawPeak = 0.0f;
            for (size_t i = 0; i < totalSamples; ++i) {
                const float s = notbas::SanitizeSample(inBuf[i]);
                const float a = fabsf(s);
                if (a > rawPeak) rawPeak = a;
                outBuf[i] = s;
            }
            m_smoothedInPeak = m_smoothedInPeak * 0.7f + rawPeak * 0.3f;
            if (writable) m_pShared->current_volume_peak = m_smoothedInPeak;

            if (!dspActive) {
                pOut->u32ValidFrameCount = frames;
                pOut->u32BufferFlags = BUFFER_VALID;
                if (writable) {
                    m_pShared->output_volume_peak = m_smoothedInPeak;
                    PublishLoad(t0, frames);
                }
                return;
            }
        }

        m_dsp.Process(outBuf, frames, params);

        float outPeak = 0.0f;
        for (size_t i = 0; i < totalSamples; ++i) {
            const float a = fabsf(outBuf[i]);
            if (a > outPeak) outPeak = a;
        }
        if (writable) {
            m_pShared->output_volume_peak = outPeak;
            PublishLoad(t0, frames);
        }

        pOut->u32ValidFrameCount = frames;
        pOut->u32BufferFlags = BUFFER_VALID;
    }

    STDMETHOD_(UINT32, CalcInputFrames)(UINT32 u32OutputFrameCount) override {
        return u32OutputFrameCount;
    }

    STDMETHOD_(UINT32, CalcOutputFrames)(UINT32 u32InputFrameCount) override {
        return u32InputFrameCount;
    }

    static const APO_REG_PROPERTIES* GetStaticRegProps() {
        return &sm_RegProperties.m_Properties;
    }

private:
    HRESULT NegotiateFloatFormat(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedFormat,
        IAudioMediaType** ppSupportedFormat)
    {
        if (!pRequestedFormat) return E_POINTER;
        if (ppSupportedFormat) *ppSupportedFormat = nullptr;

        UNCOMPRESSEDAUDIOFORMAT req{};
        BOOL compressed = FALSE;
        bool reqOk = (SUCCEEDED(pRequestedFormat->IsCompressedFormat(&compressed)) && !compressed &&
                      SUCCEEDED(pRequestedFormat->GetUncompressedAudioFormat(&req)));

        UNCOMPRESSEDAUDIOFORMAT opp{};
        bool oppOk = false;
        if (pOppositeFormat) {
            BOOL oppComp = FALSE;
            if (SUCCEEDED(pOppositeFormat->IsCompressedFormat(&oppComp)) && !oppComp &&
                SUCCEEDED(pOppositeFormat->GetUncompressedAudioFormat(&opp))) {
                oppOk = (opp.dwSamplesPerFrame >= 1 && opp.dwSamplesPerFrame <= MAX_CHANNELS &&
                         opp.fFramesPerSecond >= 8000.0f && opp.fFramesPerSecond <= 192000.0f);
            }
        }

        FLOAT32 targetFps = 48000.0f;
        if (oppOk) {
            targetFps = opp.fFramesPerSecond;
        } else if (reqOk && req.fFramesPerSecond >= 8000.0f && req.fFramesPerSecond <= 192000.0f) {
            targetFps = req.fFramesPerSecond;
        }

        UINT32 targetCh = 1;
        if (oppOk) {
            targetCh = opp.dwSamplesPerFrame;
        } else if (reqOk && req.dwSamplesPerFrame >= 1) {
            targetCh = (req.dwSamplesPerFrame <= MAX_CHANNELS) ? req.dwSamplesPerFrame : MAX_CHANNELS;
        }

        const bool reqIsFloat32 = reqOk &&
            IsEqualCLSID(req.guidFormatType, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) &&
            req.dwBytesPerSampleContainer == 4 &&
            req.dwValidBitsPerSample == 32 &&
            fabsf(req.fFramesPerSecond - targetFps) < 1.0f &&
            req.dwSamplesPerFrame == targetCh;

        if (reqIsFloat32) {
            return S_OK;
        }
        if (!ppSupportedFormat) {
            return APOERR_FORMAT_NOT_SUPPORTED;
        }

        UNCOMPRESSEDAUDIOFORMAT sugg{};
        sugg.guidFormatType = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        sugg.dwSamplesPerFrame = targetCh;
        sugg.dwBytesPerSampleContainer = 4;
        sugg.dwValidBitsPerSample = 32;
        sugg.fFramesPerSecond = targetFps;
        if (oppOk && opp.dwSamplesPerFrame == targetCh && opp.dwChannelMask != 0) {
            sugg.dwChannelMask = opp.dwChannelMask;
        } else if (reqOk && req.dwSamplesPerFrame == targetCh && req.dwChannelMask != 0) {
            sugg.dwChannelMask = req.dwChannelMask;
        } else {
            sugg.dwChannelMask = (targetCh == 1) ? 0x4 : ((targetCh == 2) ? 0x3 : 0);
        }

        HRESULT hr = CreateAudioMediaTypeFromUncompressedAudioFormat(&sugg, ppSupportedFormat);
        if (FAILED(hr) || !*ppSupportedFormat) {
            *ppSupportedFormat = nullptr;
            return APOERR_FORMAT_NOT_SUPPORTED;
        }
        return S_FALSE;
    }

    void OpenSharedMemory() {
        if (m_pShared) return;
        m_bSharedWritable = false;

        m_hStateFile = CreateFileW(
            NOTBAS_STATE_FILE,
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );
        if (m_hStateFile == INVALID_HANDLE_VALUE) {
            m_hStateFile = CreateFileW(
                NOTBAS_STATE_FILE,
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL,
                nullptr
            );
            if (m_hStateFile == INVALID_HANDLE_VALUE) return;

            m_hMapFile = CreateFileMappingW(m_hStateFile, nullptr, PAGE_READONLY, 0, sizeof(NotBasSharedState), nullptr);
            if (m_hMapFile) {
                m_pShared = static_cast<NotBasSharedState*>(MapViewOfFile(m_hMapFile, FILE_MAP_READ, 0, 0, sizeof(NotBasSharedState)));
            }
            return;
        }

        m_hMapFile = CreateFileMappingW(m_hStateFile, nullptr, PAGE_READWRITE, 0, sizeof(NotBasSharedState), nullptr);
        if (m_hMapFile) {
            m_pShared = static_cast<NotBasSharedState*>(MapViewOfFile(m_hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(NotBasSharedState)));
            if (m_pShared) m_bSharedWritable = true;
        }
    }

    void CloseSharedMemory() {
        if (m_pShared) { UnmapViewOfFile(m_pShared); m_pShared = nullptr; }
        if (m_hMapFile) { CloseHandle(m_hMapFile); m_hMapFile = nullptr; }
        if (m_hStateFile != INVALID_HANDLE_VALUE) { CloseHandle(m_hStateFile); m_hStateFile = INVALID_HANDLE_VALUE; }
        m_bSharedWritable = false;
    }

private:
    CNondelegatingUnknown m_innerUnknown;
    IUnknown* m_pUnkOuter = nullptr;
    volatile LONG m_cRef = 1;
    HANDLE m_hStateFile = INVALID_HANDLE_VALUE;
    HANDLE m_hMapFile = nullptr;
    NotBasSharedState* m_pShared = nullptr;
    bool m_bSharedWritable = false;
    ULONGLONG m_lastMapRetryMs = 0;

    // Publishes the share of the real-time budget this block used (smoothed, in percent).
    void PublishLoad(const LARGE_INTEGER& t0, UINT32 frames) {
        if (!m_pShared || !m_bSharedWritable || frames == 0 || m_sampleRate <= 0.0f) return;
        LARGE_INTEGER t1{};
        QueryPerformanceCounter(&t1);
        const double spent = static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(QpcFrequency());
        const double budget = static_cast<double>(frames) / static_cast<double>(m_sampleRate);
        const float load = static_cast<float>(100.0 * spent / budget);
        m_loadSm = m_loadSm * 0.9f + load * 0.1f;
        m_pShared->dsp_load = m_loadSm;
    }

    float  m_sampleRate = 48000.0f;
    UINT32 m_channels   = 1;
    float  m_smoothedInPeak = 0.0f;
    float  m_loadSm = 0.0f;
    notbas::NotBasDsp m_dsp;

    static CRegAPOProperties<1> sm_RegProperties;
};

CRegAPOProperties<1> CNotBasAPO::sm_RegProperties(
    CLSID_NotBasAPO,
    L"NotBas v3 Audio Engine",
    L"notbas",
    NOTBAS_VER_MAJOR,
    NOTBAS_VER_MINOR,
    __uuidof(IAudioProcessingObject),
    static_cast<APO_FLAG>(APO_FLAG_INPLACE | APO_FLAG_FRAMESPERSECOND_MUST_MATCH),
    1, 1,
    1, 1,
    0xFFFFFFFF
);

class CNotBasClassFactory final : public IClassFactory {
public:
    CNotBasClassFactory() { InterlockedIncrement(&g_cModuleRef); }
    ~CNotBasClassFactory() { InterlockedDecrement(&g_cModuleRef); }

    STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    STDMETHOD_(ULONG, AddRef)() override {
        return static_cast<ULONG>(InterlockedIncrement(&m_cRef));
    }

    STDMETHOD_(ULONG, Release)() override {
        LONG c = InterlockedDecrement(&m_cRef);
        if (c == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(c);
    }

    STDMETHOD(CreateInstance)(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (pUnkOuter != nullptr && !IsEqualIID(riid, IID_IUnknown)) {
            return CLASS_E_NOAGGREGATION;
        }

        CNotBasAPO* pObj = new (std::nothrow) CNotBasAPO(pUnkOuter);
        if (!pObj) return E_OUTOFMEMORY;

        HRESULT hr = pObj->NondelegatingQueryInterface(riid, ppv);
        pObj->NondelegatingRelease();
        return hr;
    }

    STDMETHOD(LockServer)(BOOL fLock) override {
        if (fLock) InterlockedIncrement(&g_cModuleRef);
        else InterlockedDecrement(&g_cModuleRef);
        return S_OK;
    }

private:
    volatile LONG m_cRef = 1;
};

HRESULT RegisterComServer(const wchar_t* dllPath) {
    wchar_t keyPath[256];
    StringCchPrintfW(keyPath, 256, L"SOFTWARE\\Classes\\CLSID\\%s", NOTBAS_APO_CLSID_STR);

    HKEY hClsid = nullptr;
    LONG err = RegCreateKeyExW(HKEY_LOCAL_MACHINE, keyPath, 0, nullptr, 0, KEY_WRITE, nullptr, &hClsid, nullptr);
    if (err != ERROR_SUCCESS) return HRESULT_FROM_WIN32(err);

    const wchar_t* desc = L"NotBas v3 Audio Engine";
    RegSetValueExW(hClsid, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(desc), static_cast<DWORD>((wcslen(desc) + 1) * sizeof(wchar_t)));

    HKEY hInproc = nullptr;
    err = RegCreateKeyExW(hClsid, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &hInproc, nullptr);
    if (err == ERROR_SUCCESS) {
        RegSetValueExW(hInproc, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(dllPath), static_cast<DWORD>((wcslen(dllPath) + 1) * sizeof(wchar_t)));
        const wchar_t* tm = L"Both";
        RegSetValueExW(hInproc, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(tm), static_cast<DWORD>((wcslen(tm) + 1) * sizeof(wchar_t)));
        RegCloseKey(hInproc);
    }
    RegCloseKey(hClsid);
    return HRESULT_FROM_WIN32(err);
}

void UnregisterComServer() {
    wchar_t keyPath[256];
    StringCchPrintfW(keyPath, 256, L"SOFTWARE\\Classes\\CLSID\\%s", NOTBAS_APO_CLSID_STR);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, keyPath);
}

} // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_hModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (!IsEqualCLSID(rclsid, CLSID_NotBasAPO)) return CLASS_E_CLASSNOTAVAILABLE;

    CNotBasClassFactory* pFactory = new (std::nothrow) CNotBasClassFactory();
    if (!pFactory) return E_OUTOFMEMORY;

    HRESULT hr = pFactory->QueryInterface(riid, ppv);
    pFactory->Release();
    return hr;
}

STDAPI DllCanUnloadNow(void) {
    return (g_cModuleRef == 0) ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer(void) {
    wchar_t dllPath[MAX_PATH]{};
    if (!GetModuleFileNameW(g_hModule, dllPath, MAX_PATH)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    HRESULT hr = RegisterComServer(dllPath);
    if (FAILED(hr)) return hr;

    hr = RegisterAPO(CNotBasAPO::GetStaticRegProps());
    if (FAILED(hr)) {
        UnregisterComServer();
        return hr;
    }
    return S_OK;
}

STDAPI DllUnregisterServer(void) {
    UnregisterAPO(CLSID_NotBasAPO);
    UnregisterComServer();
    return S_OK;
}
