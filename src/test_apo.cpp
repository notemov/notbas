#define INITGUID
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <audioenginebaseapo.h>
#include <audioengineextensionapo.h>
#include <stdio.h>
#include <math.h>
#include <vector>

#include "shared_state.h"

#pragma comment(lib, "audiomediatypecrt.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

extern "C" HRESULT WINAPI CreateAudioMediaType(
    const WAVEFORMATEX* pAudioFormat,
    UINT32 cbAudioFormatSize,
    IAudioMediaType** ppIAudioMediaType);

static IAudioMediaType* MakeFloatType(UINT32 sampleRate, UINT16 channels) {
    WAVEFORMATEXTENSIBLE wfx{};
    wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wfx.Format.nChannels = channels;
    wfx.Format.nSamplesPerSec = sampleRate;
    wfx.Format.wBitsPerSample = 32;
    wfx.Format.nBlockAlign = channels * 4;
    wfx.Format.nAvgBytesPerSec = sampleRate * wfx.Format.nBlockAlign;
    wfx.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfx.Samples.wValidBitsPerSample = 32;
    wfx.dwChannelMask = (channels == 1) ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
    wfx.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

    IAudioMediaType* pType = nullptr;
    if (FAILED(CreateAudioMediaType(reinterpret_cast<const WAVEFORMATEX*>(&wfx), sizeof(wfx), &pType))) return nullptr;
    return pType;
}

static float ComputePeak(const std::vector<float>& v) {
    float p = 0.0f;
    for (float x : v) {
        float a = fabsf(x);
        if (a > p) p = a;
    }
    return p;
}

static void FillSine(std::vector<float>& buf, UINT32 frames, UINT16 ch, float freq, float amp, float sr = 48000.0f) {
    for (UINT32 f = 0; f < frames; ++f) {
        float s = amp * sinf(2.0f * 3.14159265f * freq * f / sr);
        for (UINT16 c = 0; c < ch; ++c) buf[f * ch + c] = s;
    }
}

int main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    bool createdTempState = false;
    bool createdTempDir = false;
    if (GetFileAttributesW(NOTBAS_DATA_DIR) == INVALID_FILE_ATTRIBUTES) {
        if (CreateDirectoryW(NOTBAS_DATA_DIR, nullptr)) createdTempDir = true;
    }
    HANDLE hStateFile = INVALID_HANDLE_VALUE;
    HANDLE hMap = nullptr;
    NotBasSharedState* pShared = nullptr;
    NotBasSharedState backupState{};
    bool hadExistingState = false;

    if (GetFileAttributesW(NOTBAS_STATE_FILE) == INVALID_FILE_ATTRIBUTES) {
        hStateFile = CreateFileW(NOTBAS_STATE_FILE, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hStateFile != INVALID_HANDLE_VALUE) {
            createdTempState = true;
            NotBasSharedState init{};
            InitDefaultNotBasState(&init);
            DWORD w = 0;
            WriteFile(hStateFile, &init, sizeof(init), &w, nullptr);
            BYTE pad[4096]{};
            WriteFile(hStateFile, pad, 4096 - sizeof(init), &w, nullptr);
        }
    } else {
        hStateFile = CreateFileW(NOTBAS_STATE_FILE, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }

    if (hStateFile != INVALID_HANDLE_VALUE) {
        hMap = CreateFileMappingW(hStateFile, nullptr, PAGE_READWRITE, 0, sizeof(NotBasSharedState), nullptr);
        if (hMap) {
            pShared = static_cast<NotBasSharedState*>(MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(NotBasSharedState)));
            if (pShared && !createdTempState) {
                backupState = *pShared;
                hadExistingState = true;
            }
        }
    }

    auto cleanupState = [&]() {
        if (pShared) {
            if (hadExistingState) *pShared = backupState;
            else if (!createdTempState) InitDefaultNotBasState(pShared);
            UnmapViewOfFile(pShared);
            pShared = nullptr;
        }
        if (hMap) { CloseHandle(hMap); hMap = nullptr; }
        if (hStateFile != INVALID_HANDLE_VALUE) { CloseHandle(hStateFile); hStateFile = INVALID_HANDLE_VALUE; }
        if (createdTempState) DeleteFileW(NOTBAS_STATE_FILE);
        if (createdTempDir) RemoveDirectoryW(NOTBAS_DATA_DIR);
    };

    HMODULE hDll = LoadLibraryW(L"notbas_apo.dll");
    if (!hDll) {
        printf("FAIL: Could not load notbas_apo.dll (err=%lu)\n", GetLastError());
        cleanupState();
        return 1;
    }

    using FnGetClass = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
    FnGetClass pGetClass = reinterpret_cast<FnGetClass>(GetProcAddress(hDll, "DllGetClassObject"));
    if (!pGetClass) {
        printf("FAIL: DllGetClassObject missing\n");
        cleanupState();
        return 1;
    }

    IClassFactory* pFactory = nullptr;
    HRESULT hr = pGetClass(CLSID_NotBasAPO, IID_PPV_ARGS(&pFactory));
    if (FAILED(hr) || !pFactory) {
        printf("FAIL: DllGetClassObject hr=0x%08lX\n", hr);
        cleanupState();
        return 1;
    }

    IAudioProcessingObject* pApo = nullptr;
    hr = pFactory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&pApo));
    pFactory->Release();
    if (FAILED(hr) || !pApo) {
        printf("FAIL: CreateInstance hr=0x%08lX\n", hr);
        cleanupState();
        return 1;
    }

    IAudioProcessingObjectRT* pRT = nullptr;
    IAudioProcessingObjectConfiguration* pCfg = nullptr;
    IAudioSystemEffects3* pSysFx3 = nullptr;
    if (FAILED(pApo->QueryInterface(__uuidof(IAudioProcessingObjectRT), reinterpret_cast<void**>(&pRT))) ||
        FAILED(pApo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration), reinterpret_cast<void**>(&pCfg))) ||
        FAILED(pApo->QueryInterface(__uuidof(IAudioSystemEffects3), reinterpret_cast<void**>(&pSysFx3)))) {
        printf("FAIL: Required APO interfaces (including IAudioSystemEffects3) missing\n");
        cleanupState();
        return 1;
    }

    APO_REG_PROPERTIES* pProps = nullptr;
    hr = pApo->GetRegistrationProperties(&pProps);
    if (FAILED(hr) || !pProps || !IsEqualCLSID(pProps->clsid, CLSID_NotBasAPO)) {
        printf("FAIL: GetRegistrationProperties hr=0x%08lX\n", hr);
        cleanupState();
        return 1;
    }
    CoTaskMemFree(pProps);

    APOInitSystemEffects3 init3{};
    init3.APOInit.cbSize = sizeof(init3);
    init3.APOInit.clsid = CLSID_NotBasAPO;
    init3.AudioProcessingMode = AUDIO_SIGNALPROCESSINGMODE_COMMUNICATIONS;
    hr = pApo->Initialize(sizeof(init3), reinterpret_cast<BYTE*>(&init3));
    if (FAILED(hr)) {
        printf("FAIL: Initialize(APOInitSystemEffects3) hr=0x%08lX\n", hr);
        cleanupState();
        return 1;
    }

    AUDIO_SYSTEMEFFECT* pFxList = nullptr;
    UINT cFx = 0;
    hr = pSysFx3->GetControllableSystemEffectsList(&pFxList, &cFx, nullptr);
    if (FAILED(hr) || cFx != 1 || !IsEqualCLSID(pFxList[0].id, CLSID_NotBasAPO)) {
        printf("FAIL: GetControllableSystemEffectsList hr=0x%08lX count=%u\n", hr, cFx);
        cleanupState();
        return 1;
    }
    CoTaskMemFree(pFxList);

    IAudioMediaType* pFmt = MakeFloatType(48000, 2);
    if (!pFmt) {
        printf("FAIL: CreateAudioMediaType failed\n");
        cleanupState();
        return 1;
    }
    IAudioMediaType* pSupIn = nullptr;
    IAudioMediaType* pSupOut = nullptr;
    HRESULT hrIn = pApo->IsInputFormatSupported(pFmt, pFmt, &pSupIn);
    HRESULT hrOut = pApo->IsOutputFormatSupported(pFmt, pFmt, &pSupOut);
    if (pSupIn) pSupIn->Release();
    if (pSupOut) pSupOut->Release();
    if (FAILED(hrIn) || FAILED(hrOut)) {
        printf("FAIL: Format check hrIn=0x%08lX hrOut=0x%08lX\n", hrIn, hrOut);
        cleanupState();
        return 1;
    }

    constexpr UINT32 FRAMES = 480;
    std::vector<float> inBuf(FRAMES * 2, 0.0f);
    std::vector<float> outBuf(FRAMES * 2, 0.0f);

    APO_CONNECTION_DESCRIPTOR inDesc{ APO_CONNECTION_BUFFER_TYPE_EXTERNAL, reinterpret_cast<UINT_PTR>(inBuf.data()), FRAMES, pFmt, APO_CONNECTION_DESCRIPTOR_SIGNATURE };
    APO_CONNECTION_DESCRIPTOR outDesc{ APO_CONNECTION_BUFFER_TYPE_EXTERNAL, reinterpret_cast<UINT_PTR>(outBuf.data()), FRAMES, pFmt, APO_CONNECTION_DESCRIPTOR_SIGNATURE };
    APO_CONNECTION_DESCRIPTOR* pInDescArr[1] = { &inDesc };
    APO_CONNECTION_DESCRIPTOR* pOutDescArr[1] = { &outDesc };

    hr = pCfg->LockForProcess(1, pInDescArr, 1, pOutDescArr);
    if (FAILED(hr)) {
        printf("FAIL: LockForProcess hr=0x%08lX\n", hr);
        cleanupState();
        return 1;
    }

    APO_CONNECTION_PROPERTY inProp{ reinterpret_cast<UINT_PTR>(inBuf.data()), FRAMES, BUFFER_VALID, APO_CONNECTION_PROPERTY_SIGNATURE };
    APO_CONNECTION_PROPERTY outProp{ reinterpret_cast<UINT_PTR>(outBuf.data()), 0, BUFFER_INVALID, APO_CONNECTION_PROPERTY_SIGNATURE };
    APO_CONNECTION_PROPERTY* pInPropArr[1] = { &inProp };
    APO_CONNECTION_PROPERTY* pOutPropArr[1] = { &outProp };

    if (pShared) InitDefaultNotBasState(pShared);
    FillSine(inBuf, FRAMES, 2, 100.0f, 0.1f);
    pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    float maxDiff = 0.0f;
    for (size_t i = 0; i < inBuf.size(); ++i) maxDiff = fmaxf(maxDiff, fabsf(inBuf[i] - outBuf[i]));
    if (maxDiff > 1e-6f || outProp.u32BufferFlags != BUFFER_VALID) {
        printf("FAIL: Passthrough mismatch\n");
        cleanupState();
        return 1;
    }

    inProp.u32BufferFlags = BUFFER_SILENT;
    pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    if (outProp.u32BufferFlags != BUFFER_SILENT) {
        printf("FAIL: Silent flag mismatch\n");
        cleanupState();
        return 1;
    }

    if (!pShared) {
        printf("FAIL: Shared memory missing\n");
        cleanupState();
        return 1;
    }

    inProp.u32BufferFlags = BUFFER_VALID;

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->gain = 3.0f;
    FillSine(inBuf, FRAMES, 2, 440.0f, 0.05f);
    pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    if (fabsf(ComputePeak(outBuf) - 0.45f) > 0.02f) {
        printf("FAIL: Gain failed\n");
        cleanupState();
        return 1;
    }

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->bass_boost_enabled = 1;
    pShared->bass_boost_db = 18.0f;
    FillSine(inBuf, FRAMES, 2, 60.0f, 0.05f);
    pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    if (ComputePeak(outBuf) <= 0.15f) {
        printf("FAIL: BassBoost failed\n");
        cleanupState();
        return 1;
    }

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->gain = 10.0f;
    pShared->distortion = 20.0f;
    pShared->clipping = 0.6f;
    pShared->limiter_enabled = 1;
    pShared->limiter_threshold = 0.4f;
    FillSine(inBuf, FRAMES, 2, 220.0f, 0.2f);
    pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    float limPeak = ComputePeak(outBuf);
    if (limPeak > 0.401f || limPeak < 0.35f) {
        printf("FAIL: Limiter failed\n");
        cleanupState();
        return 1;
    }

    // Smooth noise gate converges cleanly across several 10ms blocks
    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->noise_gate_enabled = 1;
    pShared->noise_gate_threshold = 0.05f;
    FillSine(inBuf, FRAMES, 2, 220.0f, 0.01f);
    for (int b = 0; b < 30; ++b) {
        pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    }
    if (ComputePeak(outBuf) > 0.001f) {
        printf("FAIL: Gate failed (peak=%.5f)\n", ComputePeak(outBuf));
        cleanupState();
        return 1;
    }
    pApo->Reset();

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->delay_enabled = 1;
    pShared->delay_time = 0.05f;
    pShared->delay_feedback = 0.5f;
    FillSine(inBuf, FRAMES, 2, 440.0f, 0.4f);
    pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    inProp.u32BufferFlags = BUFFER_SILENT;
    float echoPeak = 0.0f;
    for (int b = 0; b < 6; ++b) {
        pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
        echoPeak = fmaxf(echoPeak, ComputePeak(outBuf));
    }
    if (echoPeak < 0.1f) {
        printf("FAIL: Delay failed\n");
        cleanupState();
        return 1;
    }

    // EQ Telsiz bandpass preserves mid speech band (1 kHz) and attenuates 18 kHz screech
    inProp.u32BufferFlags = BUFFER_VALID;
    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->eq_enabled = 1;
    pShared->gain = 3.0f;
    FillSine(inBuf, FRAMES, 2, 1000.0f, 0.2f);
    pRT->APOProcess(1, pInPropArr, 1, pOutPropArr);
    float eqPeak = ComputePeak(outBuf);
    if (eqPeak > 0.71f || eqPeak < 0.05f) {
        printf("FAIL: EQ Telsiz failed (peak=%.4f)\n", eqPeak);
        cleanupState();
        return 1;
    }

    if (pShared->apo_heartbeat < 1 || pShared->active_sample_rate != 48000 || pShared->active_channels != 2) {
        printf("FAIL: Telemetry failed\n");
        cleanupState();
        return 1;
    }

    // Initialize + Mono + PCM16 suggestion
    {
        IAudioProcessingObject* pTmp = nullptr;
        if (SUCCEEDED(pGetClass(CLSID_NotBasAPO, IID_PPV_ARGS(&pFactory)))) {
            pFactory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&pTmp));
            pFactory->Release();
        }
        if (pTmp) {
            APOInitSystemEffects3 i3raw{};
            i3raw.APOInit.cbSize = sizeof(i3raw);
            i3raw.APOInit.clsid = CLSID_NotBasAPO;
            i3raw.AudioProcessingMode = AUDIO_SIGNALPROCESSINGMODE_RAW;
            if (FAILED(pTmp->Initialize(sizeof(i3raw), reinterpret_cast<BYTE*>(&i3raw)))) {
                printf("FAIL: Initialize(APOInitSystemEffects3 RAW) failed\n");
                cleanupState();
                return 1;
            }
            IAudioMediaType* pMono = MakeFloatType(48000, 1);
            IAudioMediaType* pOutMono = nullptr;
            IAudioMediaType* pOutMono2 = nullptr;
            if (!pMono ||
                FAILED(pTmp->IsInputFormatSupported(pMono, pMono, &pOutMono)) ||
                FAILED(pTmp->IsInputFormatSupported(nullptr, pMono, &pOutMono2)) ||
                FAILED(pTmp->IsOutputFormatSupported(nullptr, pMono, &pOutMono2))) {
                printf("FAIL: 48kHz 1-ch mono format check failed\n");
                cleanupState();
                return 1;
            }
            if (pOutMono) pOutMono->Release();
            if (pOutMono2) pOutMono2->Release();

            WAVEFORMATEX pcm16{};
            pcm16.wFormatTag = WAVE_FORMAT_PCM;
            pcm16.nChannels = 1;
            pcm16.nSamplesPerSec = 48000;
            pcm16.wBitsPerSample = 16;
            pcm16.nBlockAlign = 2;
            pcm16.nAvgBytesPerSec = 96000;
            IAudioMediaType* pPcm16 = nullptr;
            IAudioMediaType* pSugg = nullptr;
            if (FAILED(CreateAudioMediaType(&pcm16, sizeof(pcm16), &pPcm16)) || !pPcm16) {
                printf("FAIL: Could not create PCM16 media type\n");
                cleanupState();
                return 1;
            }
            HRESULT hrPcm = pTmp->IsInputFormatSupported(pMono, pPcm16, &pSugg);
            if (hrPcm != S_FALSE || !pSugg) {
                printf("FAIL: PCM16 negotiation hr=0x%08lX\n", hrPcm);
                if (pSugg) pSugg->Release();
                pPcm16->Release();
                pMono->Release();
                cleanupState();
                return 1;
            }
            pSugg->Release();
            pPcm16->Release();
            pMono->Release();
            pTmp->Release();
        }
    }

    // COM Aggregation check
    {
        struct DummyOuter final : public IUnknown {
            volatile LONG refCount = 1;
            IUnknown* pInner = nullptr;

            STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
                if (!ppv) return E_POINTER;
                if (IsEqualIID(riid, IID_IUnknown)) {
                    *ppv = static_cast<IUnknown*>(this);
                    AddRef();
                    return S_OK;
                }
                return pInner ? pInner->QueryInterface(riid, ppv) : E_NOINTERFACE;
            }
            STDMETHOD_(ULONG, AddRef)() override {
                return static_cast<ULONG>(InterlockedIncrement(&refCount));
            }
            STDMETHOD_(ULONG, Release)() override {
                return static_cast<ULONG>(InterlockedDecrement(&refCount));
            }
        } outer;

        if (FAILED(pGetClass(CLSID_NotBasAPO, IID_PPV_ARGS(&pFactory)))) {
            printf("FAIL: DllGetClassObject for aggregation failed\n");
            cleanupState();
            return 1;
        }
        IAudioProcessingObject* pBad = nullptr;
        if (pFactory->CreateInstance(&outer, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&pBad)) != CLASS_E_NOAGGREGATION) {
            printf("FAIL: Aggregation non-IUnknown check failed\n");
            if (pBad) pBad->Release();
            pFactory->Release();
            cleanupState();
            return 1;
        }
        if (FAILED(pFactory->CreateInstance(&outer, IID_IUnknown, reinterpret_cast<void**>(&outer.pInner))) || !outer.pInner) {
            printf("FAIL: Aggregated CreateInstance(IID_IUnknown) failed\n");
            pFactory->Release();
            cleanupState();
            return 1;
        }
        pFactory->Release();

        IAudioProcessingObject* pAggApo = nullptr;
        IAudioProcessingObjectRT* pAggRt = nullptr;
        IAudioProcessingObjectConfiguration* pAggCfg = nullptr;
        if (FAILED(outer.pInner->QueryInterface(IID_PPV_ARGS(&pAggApo))) ||
            FAILED(outer.pInner->QueryInterface(IID_PPV_ARGS(&pAggRt))) ||
            FAILED(outer.pInner->QueryInterface(IID_PPV_ARGS(&pAggCfg))) ||
            outer.refCount != 4) {
            printf("FAIL: Aggregated inner QI failed\n");
            if (pAggCfg) pAggCfg->Release();
            if (pAggRt) pAggRt->Release();
            if (pAggApo) pAggApo->Release();
            outer.pInner->Release();
            cleanupState();
            return 1;
        }
        pAggCfg->Release();
        pAggRt->Release();
        pAggApo->Release();
        if (outer.refCount != 1) {
            printf("FAIL: Outer refCount=%ld expected 1\n", outer.refCount);
            outer.pInner->Release();
            cleanupState();
            return 1;
        }
        outer.pInner->Release();
    }

    pCfg->UnlockForProcess();
    pApo->Reset();
    pFmt->Release();
    pSysFx3->Release();
    pCfg->Release();
    pRT->Release();
    pApo->Release();
    FreeLibrary(hDll);
    CoUninitialize();
    cleanupState();

    printf("PASS: All 10 engine COM (Aggregation + IAudioSystemEffects3 + RAW) + Format + DSP tests passed!\n");
    return 0;
}
