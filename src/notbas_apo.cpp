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
#include "shared_state.h"

#pragma comment(lib, "audiobaseprocessingobject.lib")
#pragma comment(lib, "audiomediatypecrt.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "uuid.lib")

namespace {

HMODULE g_hModule = nullptr;
volatile LONG g_cModuleRef = 0;

static constexpr UINT32 MAX_CHANNELS = 8;
static constexpr float MAX_DELAY_SECONDS = 2.0f;
static constexpr UINT32 MAX_DELAY_FRAMES = 384000; // 2s * 192kHz

inline float ClampFloat(float v, float lo, float hi) {
    if (!(v == v)) return 0.0f;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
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
        ResetFilterState();
        OpenSharedMemory();
        if (m_pShared && m_bSharedWritable) {
            InterlockedIncrement(&m_pShared->apo_instances);
        }
    }

    ~CNotBasAPO() override {
        if (m_pShared && m_bSharedWritable) {
            InterlockedDecrement(&m_pShared->apo_instances);
        }
        FreeDelayBuffer();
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
        ResetFilterState();
        if (m_pDelayBuffer && m_delayBufSamples > 0) {
            memset(m_pDelayBuffer, 0, m_delayBufSamples * sizeof(float));
        }
        m_delayWritePtr = 0;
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

        UINT32 bufCh = (m_channels <= MAX_CHANNELS) ? m_channels : MAX_CHANNELS;
        UINT32 maxFrames = static_cast<UINT32>(m_sampleRate * MAX_DELAY_SECONDS);
        if (maxFrames > MAX_DELAY_FRAMES) maxFrames = MAX_DELAY_FRAMES;
        if (maxFrames < 4096) maxFrames = 4096;

        m_delayBufFrames = maxFrames;
        m_delayBufChannels = bufCh;
        size_t totalFloats = static_cast<size_t>(maxFrames) * bufCh;

        FreeDelayBuffer();
        m_pDelayBuffer = static_cast<float*>(VirtualAlloc(nullptr, totalFloats * sizeof(float), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (m_pDelayBuffer) {
            VirtualLock(m_pDelayBuffer, totalFloats * sizeof(float));
            m_delayBufSamples = totalFloats;
        } else {
            m_delayBufSamples = 0;
        }
        m_delayWritePtr = 0;
        ResetFilterState();

        if (m_pShared && m_bSharedWritable) {
            m_pShared->active_sample_rate = static_cast<UINT32>(m_sampleRate);
            m_pShared->active_channels = m_channels;
        }
        return S_OK;
    }

    STDMETHOD(UnlockForProcess)(void) override {
        FreeDelayBuffer();
        ResetFilterState();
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

        bool  fxOn       = false;
        float gain       = 1.0f;
        float dist       = 1.0f;
        float clip       = 1.0f;
        bool  limOn      = false;
        float limThresh  = 0.8f;
        bool  gateOn     = false;
        float gateThresh = 0.005f;
        bool  delayOn    = false;
        float delayTime  = 0.3f;
        float delayFb    = 0.5f;
        bool  eqOn       = false;
        bool  bassOn     = false;
        float bassDb     = 0.0f;

        if (m_pShared && m_pShared->magic == NOTBAS_STATE_MAGIC) {
            fxOn       = (m_pShared->effects_enabled != 0);
            gain       = ClampFloat(m_pShared->gain, 0.0f, 50.0f);
            dist       = ClampFloat(m_pShared->distortion, 1.0f, 100.0f);
            clip       = ClampFloat(m_pShared->clipping, 0.01f, 1.0f);
            limOn      = (m_pShared->limiter_enabled != 0);
            limThresh  = ClampFloat(m_pShared->limiter_threshold, 0.1f, 1.0f);
            gateOn     = (m_pShared->noise_gate_enabled != 0);
            gateThresh = ClampFloat(m_pShared->noise_gate_threshold, 0.001f, 0.05f);
            delayOn    = (m_pShared->delay_enabled != 0);
            delayTime  = ClampFloat(m_pShared->delay_time, 0.05f, 1.0f);
            delayFb    = ClampFloat(m_pShared->delay_feedback, 0.0f, 0.9f);
            eqOn       = (m_pShared->eq_enabled != 0);
            bassOn     = (m_pShared->bass_boost_enabled != 0);
            bassDb     = ClampFloat(m_pShared->bass_boost_db, 0.0f, 30.0f);

            if (m_bSharedWritable) {
                InterlockedIncrement64(&m_pShared->apo_heartbeat);
                m_pShared->last_tick_ms = GetTickCount64();
                m_pShared->active_sample_rate = static_cast<UINT32>(m_sampleRate);
                m_pShared->active_channels = channels;
            }
        }

        if (inSilent || !inBuf) {
            m_smoothedInPeak *= 0.7f;
            if (m_pShared && m_bSharedWritable) m_pShared->current_volume_peak = m_smoothedInPeak;

            if (!fxOn || !delayOn || !m_pDelayBuffer) {
                if (inBuf != outBuf) {
                    memset(outBuf, 0, totalSamples * sizeof(float));
                }
                pOut->u32ValidFrameCount = frames;
                pOut->u32BufferFlags = BUFFER_SILENT;
                if (m_pShared && m_bSharedWritable) m_pShared->output_volume_peak = 0.0f;
                return;
            }
            memset(outBuf, 0, totalSamples * sizeof(float));
        } else {
            float rawPeak = 0.0f;
            for (size_t i = 0; i < totalSamples; ++i) {
                float s = inBuf[i];
                if (!(s == s)) s = 0.0f;
                float a = fabsf(s);
                if (a > rawPeak) rawPeak = a;
                if (outBuf != inBuf) outBuf[i] = s;
            }
            m_smoothedInPeak = m_smoothedInPeak * 0.7f + rawPeak * 0.3f;
            if (m_pShared && m_bSharedWritable) m_pShared->current_volume_peak = m_smoothedInPeak;

            if (!fxOn) {
                pOut->u32ValidFrameCount = frames;
                pOut->u32BufferFlags = BUFFER_VALID;
                if (m_pShared && m_bSharedWritable) m_pShared->output_volume_peak = m_smoothedInPeak;
                return;
            }
        }

        // 1. Noise Gate (smooth attack/release envelope)
        if (gateOn && !inSilent) {
            double sumSq = 0.0;
            float blockPeak = 0.0f;
            for (size_t i = 0; i < totalSamples; ++i) {
                double v = outBuf[i];
                float a = fabsf(outBuf[i]);
                if (a > blockPeak) blockPeak = a;
                sumSq += v * v;
            }
            float rms = static_cast<float>(sqrt(sumSq / static_cast<double>(totalSamples)));
            float level = (blockPeak > rms * 2.0f) ? blockPeak * 0.5f : rms;
            float targetGate = (level >= gateThresh) ? 1.0f : 0.02f;
            float coeff = (targetGate > m_gateGain) ? 0.65f : 0.15f;
            m_gateGain = m_gateGain * (1.0f - coeff) + targetGate * coeff;
            if (m_gateGain < 0.999f) {
                for (size_t i = 0; i < totalSamples; ++i) {
                    outBuf[i] *= m_gateGain;
                }
            }
        } else {
            m_gateGain = 1.0f;
        }

        // 2. Low-Shelf Bass Boost (110 Hz, Q=0.707)
        if (bassOn && bassDb > 0.1f) {
            UpdateBassCoefficientsIfNeeded(bassDb);
            const UINT32 procCh = (channels <= MAX_CHANNELS) ? channels : MAX_CHANNELS;
            for (UINT32 f = 0; f < frames; ++f) {
                for (UINT32 ch = 0; ch < procCh; ++ch) {
                    size_t idx = static_cast<size_t>(f) * channels + ch;
                    float x0 = outBuf[idx];
                    float y0 = m_b0 * x0 + m_b1 * m_x1[ch] + m_b2 * m_x2[ch]
                             - m_a1 * m_y1[ch] - m_a2 * m_y2[ch];
                    m_x2[ch] = m_x1[ch];
                    m_x1[ch] = x0;
                    m_y2[ch] = m_y1[ch];
                    m_y1[ch] = y0;
                    outBuf[idx] = y0;
                }
            }
        }

        // 3. Aggressive Gain (gain^2), 4. Distortion (tanh), 5. Clipping
        const float gainMult = gain * gain;
        const bool applyGain = (fabsf(gain - 1.0f) > 1e-4f);
        const bool applyDist = (dist > 1.0f);
        const bool applyClip = (clip < 1.0f);

        if (applyGain || applyDist || applyClip) {
            for (size_t i = 0; i < totalSamples; ++i) {
                float s = outBuf[i];
                if (applyGain) s *= gainMult;
                if (applyDist) {
                    s = tanhf(s * dist * 5.0f);
                    s = tanhf(s * 1.5f);
                }
                if (applyClip) {
                    if (s > clip) s = clip;
                    else if (s < -clip) s = -clip;
                }
                outBuf[i] = s;
            }
        }

        // 6. EQ Telsiz (clean 400Hz-3.2kHz style bandpass + radio crunch, no Nyquist oscillation)
        if (eqOn) {
            const UINT32 procCh = (channels <= MAX_CHANNELS) ? channels : MAX_CHANNELS;
            for (UINT32 f = 0; f < frames; ++f) {
                for (UINT32 ch = 0; ch < procCh; ++ch) {
                    size_t idx = static_cast<size_t>(f) * channels + ch;
                    float cur = outBuf[idx];
                    float hp = 0.92f * (m_lastEqHp[ch] + cur - m_lastEqSample[ch]);
                    m_lastEqSample[ch] = cur;
                    m_lastEqHp[ch] = hp;
                    float lp = m_lastEqLp[ch] + 0.35f * (hp - m_lastEqLp[ch]);
                    m_lastEqLp[ch] = lp;
                    float v = tanhf(lp * 3.5f) * 0.70f;
                    outBuf[idx] = v;
                }
            }
        }

        // 7. Limiter
        if (limOn) {
            float maxVal = 0.0f;
            for (size_t i = 0; i < totalSamples; ++i) {
                float a = fabsf(outBuf[i]);
                if (a > maxVal) maxVal = a;
            }
            if (maxVal > limThresh && maxVal > 0.0f) {
                float scale = limThresh / maxVal;
                for (size_t i = 0; i < totalSamples; ++i) {
                    outBuf[i] *= scale;
                }
            }
        }

        // 8. Delay
        if (delayOn && delayTime > 0.0f && m_pDelayBuffer && m_delayBufFrames > frames + 1) {
            UINT32 delayFrames = static_cast<UINT32>(delayTime * m_sampleRate);
            if (delayFrames >= m_delayBufFrames) delayFrames = m_delayBufFrames - 1;
            if (delayFrames > 0) {
                const UINT32 procCh = (channels <= m_delayBufChannels) ? channels : m_delayBufChannels;
                for (UINT32 f = 0; f < frames; ++f) {
                    UINT32 readFrame = (m_delayWritePtr + m_delayBufFrames - delayFrames) % m_delayBufFrames;
                    for (UINT32 ch = 0; ch < procCh; ++ch) {
                        size_t audioIdx = static_cast<size_t>(f) * channels + ch;
                        size_t rIdx = static_cast<size_t>(readFrame) * m_delayBufChannels + ch;
                        size_t wIdx = static_cast<size_t>(m_delayWritePtr) * m_delayBufChannels + ch;

                        float delayed = m_pDelayBuffer[rIdx];
                        float mixed = ClampFloat(outBuf[audioIdx] + delayed * delayFb, -1.0f, 1.0f);
                        outBuf[audioIdx] = mixed;
                        m_pDelayBuffer[wIdx] = mixed;
                    }
                    m_delayWritePtr = (m_delayWritePtr + 1) % m_delayBufFrames;
                }
            }
        }

        float outPeak = 0.0f;
        for (size_t i = 0; i < totalSamples; ++i) {
            float s = ClampFloat(outBuf[i], -1.0f, 1.0f);
            outBuf[i] = s;
            float a = fabsf(s);
            if (a > outPeak) outPeak = a;
        }
        if (m_pShared && m_bSharedWritable) m_pShared->output_volume_peak = outPeak;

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
    void ResetFilterState() {
        memset(m_lastEqSample, 0, sizeof(m_lastEqSample));
        memset(m_lastEqHp, 0, sizeof(m_lastEqHp));
        memset(m_lastEqLp, 0, sizeof(m_lastEqLp));
        memset(m_x1, 0, sizeof(m_x1));
        memset(m_x2, 0, sizeof(m_x2));
        memset(m_y1, 0, sizeof(m_y1));
        memset(m_y2, 0, sizeof(m_y2));
        m_lastBassDb = -1.0f;
        m_lastBassSr = 0.0f;
        m_gateGain = 1.0f;
    }

    void UpdateBassCoefficientsIfNeeded(float dbGain) {
        if (fabsf(dbGain - m_lastBassDb) < 0.05f && fabsf(m_sampleRate - m_lastBassSr) < 1.0f) {
            return;
        }
        m_lastBassDb = dbGain;
        m_lastBassSr = m_sampleRate;

        const double fs = (m_sampleRate > 8000.0f) ? static_cast<double>(m_sampleRate) : 48000.0;
        const double f0 = 110.0;
        const double A  = pow(10.0, static_cast<double>(dbGain) / 40.0);
        const double w0 = 2.0 * 3.14159265358979323846 * f0 / fs;
        const double cosW = cos(w0);
        const double sinW = sin(w0);
        const double alpha = sinW / 2.0 * sqrt(2.0);
        const double twoSqrtAAlpha = 2.0 * sqrt(A) * alpha;

        const double b0 = A * ((A + 1.0) - (A - 1.0) * cosW + twoSqrtAAlpha);
        const double b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW);
        const double b2 = A * ((A + 1.0) - (A - 1.0) * cosW - twoSqrtAAlpha);
        const double a0 = (A + 1.0) + (A - 1.0) * cosW + twoSqrtAAlpha;
        const double a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW);
        const double a2 = (A + 1.0) + (A - 1.0) * cosW - twoSqrtAAlpha;

        m_b0 = static_cast<float>(b0 / a0);
        m_b1 = static_cast<float>(b1 / a0);
        m_b2 = static_cast<float>(b2 / a0);
        m_a1 = static_cast<float>(a1 / a0);
        m_a2 = static_cast<float>(a2 / a0);
    }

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

    void FreeDelayBuffer() {
        if (m_pDelayBuffer) {
            VirtualFree(m_pDelayBuffer, 0, MEM_RELEASE);
            m_pDelayBuffer = nullptr;
            m_delayBufSamples = 0;
        }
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

    float  m_sampleRate = 48000.0f;
    UINT32 m_channels   = 1;
    float  m_smoothedInPeak = 0.0f;
    float  m_gateGain = 1.0f;

    float* m_pDelayBuffer = nullptr;
    size_t m_delayBufSamples = 0;
    UINT32 m_delayBufFrames = 0;
    UINT32 m_delayBufChannels = 1;
    UINT32 m_delayWritePtr = 0;

    float  m_lastEqSample[MAX_CHANNELS]{};
    float  m_lastEqHp[MAX_CHANNELS]{};
    float  m_lastEqLp[MAX_CHANNELS]{};
    float  m_x1[MAX_CHANNELS]{}, m_x2[MAX_CHANNELS]{}, m_y1[MAX_CHANNELS]{}, m_y2[MAX_CHANNELS]{};
    float  m_b0 = 1.0f, m_b1 = 0.0f, m_b2 = 0.0f, m_a1 = 0.0f, m_a2 = 0.0f;
    float  m_lastBassDb = -1.0f, m_lastBassSr = 0.0f;

    static CRegAPOProperties<1> sm_RegProperties;
};

CRegAPOProperties<1> CNotBasAPO::sm_RegProperties(
    CLSID_NotBasAPO,
    L"NotBas v2 Audio Engine",
    L"notbas",
    2,
    0,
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

    const wchar_t* desc = L"NotBas v2 Audio Engine";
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
