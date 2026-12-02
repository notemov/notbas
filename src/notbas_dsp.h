#pragma once
// notbas DSP v3 — real-time voice processing chain, independent of COM so it can be
// unit-tested and rendered offline. No allocation, locking or system calls in Process().
//
// Chain (per frame, interleaved float32):
//   Noise Gate (linked, attack/hold/release) → Pitch Shifter (dual-tap, ±12 st) →
//   Robot (ring mod) → Bass low-shelf → Gain (gain²) → Distortion (anti-aliased tanh, ADAA) →
//   Clipping → Telsiz band-pass + crunch → Delay (smoothed time, damped feedback) →
//   dry/wet fade (click-free on/off) → Limiter ceiling (linked, sample-accurate) → safety clamp
//
// Every user parameter is smoothed so slider drags and on/off toggles never click.

#include <windows.h>
#include <math.h>
#include <string.h>
#include "shared_state.h"

namespace notbas {

static constexpr UINT32 DSP_MAX_CHANNELS   = 8;
static constexpr float  DSP_MAX_DELAY_SEC  = 2.0f;
static constexpr UINT32 DSP_MAX_DELAY_FRAMES = 384000;     // 2 s @ 192 kHz
static constexpr UINT32 DSP_PITCH_BUF      = 16384;        // power of two, > 40 ms @ 192 kHz
static constexpr UINT32 DSP_PITCH_MASK     = DSP_PITCH_BUF - 1;
static constexpr double DSP_PI             = 3.14159265358979323846;

inline float DspClamp(float v, float lo, float hi) {
    if (!(v == v)) return lo;                 // NaN → low bound
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline float SanitizeSample(float s) {
    // Rejects NaN and ±Inf (and absurd values) coming from broken drivers/upstream APOs.
    if (!(s == s) || s > 1.0e6f || s < -1.0e6f) return 0.0f;
    return s;
}

struct DspParams {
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
    bool  pitchOn    = false;
    float pitchSemi  = 0.0f;
    bool  robotOn    = false;
    float robotHz    = 50.0f;
};

inline DspParams ReadDspParams(const NotBasSharedState* s) {
    DspParams p;
    if (!s || s->magic != NOTBAS_STATE_MAGIC) return p;
    p.fxOn       = (s->effects_enabled != 0);
    p.gain       = DspClamp(s->gain, 0.0f, 50.0f);
    p.dist       = DspClamp(s->distortion, 1.0f, 100.0f);
    p.clip       = DspClamp(s->clipping, 0.01f, 1.0f);
    p.limOn      = (s->limiter_enabled != 0);
    p.limThresh  = DspClamp(s->limiter_threshold, 0.1f, 1.0f);
    p.gateOn     = (s->noise_gate_enabled != 0);
    p.gateThresh = DspClamp(s->noise_gate_threshold, 0.001f, 0.05f);
    p.delayOn    = (s->delay_enabled != 0);
    p.delayTime  = DspClamp(s->delay_time, 0.05f, 1.0f);
    p.delayFb    = DspClamp(s->delay_feedback, 0.0f, 0.9f);
    p.eqOn       = (s->eq_enabled != 0);
    p.bassOn     = (s->bass_boost_enabled != 0);
    p.bassDb     = DspClamp(s->bass_boost_db, 0.0f, 30.0f);
    if (s->version >= 3) {
        p.pitchOn   = (s->pitch_enabled != 0);
        p.pitchSemi = DspClamp(s->pitch_semitones, NOTBAS_PITCH_MIN, NOTBAS_PITCH_MAX);
        p.robotOn   = (s->robot_enabled != 0);
        p.robotHz   = DspClamp(s->robot_hz, NOTBAS_ROBOT_MIN, NOTBAS_ROBOT_MAX);
    }
    return p;
}

struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;

    // RBJ cookbook designs, computed in double precision.
    void SetLowShelf(double fs, double f0, double dbGain, double q) {
        const double A = pow(10.0, dbGain / 40.0);
        const double w0 = 2.0 * DSP_PI * f0 / fs;
        const double cw = cos(w0), sw = sin(w0);
        const double alpha = sw / (2.0 * q);
        const double k = 2.0 * sqrt(A) * alpha;
        const double a0 = (A + 1.0) + (A - 1.0) * cw + k;
        b0 = static_cast<float>(A * ((A + 1.0) - (A - 1.0) * cw + k) / a0);
        b1 = static_cast<float>(2.0 * A * ((A - 1.0) - (A + 1.0) * cw) / a0);
        b2 = static_cast<float>(A * ((A + 1.0) - (A - 1.0) * cw - k) / a0);
        a1 = static_cast<float>(-2.0 * ((A - 1.0) + (A + 1.0) * cw) / a0);
        a2 = static_cast<float>(((A + 1.0) + (A - 1.0) * cw - k) / a0);
    }
    void SetHighPass(double fs, double f0, double q) {
        const double w0 = 2.0 * DSP_PI * f0 / fs;
        const double cw = cos(w0), alpha = sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = static_cast<float>((1.0 + cw) / 2.0 / a0);
        b1 = static_cast<float>(-(1.0 + cw) / a0);
        b2 = b0;
        a1 = static_cast<float>(-2.0 * cw / a0);
        a2 = static_cast<float>((1.0 - alpha) / a0);
    }
    void SetLowPass(double fs, double f0, double q) {
        const double w0 = 2.0 * DSP_PI * f0 / fs;
        const double cw = cos(w0), alpha = sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = static_cast<float>((1.0 - cw) / 2.0 / a0);
        b1 = static_cast<float>((1.0 - cw) / a0);
        b2 = b0;
        a1 = static_cast<float>(-2.0 * cw / a0);
        a2 = static_cast<float>((1.0 - alpha) / a0);
    }
};

struct BiquadState {
    float z1 = 0.0f, z2 = 0.0f;
    inline float Run(const Biquad& c, float x) {   // transposed direct form II
        const float y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

inline double LnCosh(double x) {
    const double ax = fabs(x);
    return ax + log1p(exp(-2.0 * ax)) - 0.69314718055994530942;
}

class NotBasDsp {
public:
    NotBasDsp() = default;
    ~NotBasDsp() { Release(); }
    NotBasDsp(const NotBasDsp&) = delete;
    NotBasDsp& operator=(const NotBasDsp&) = delete;

    // Non-real-time: allocate buffers for a stream format. Safe to call repeatedly.
    bool Prepare(float sampleRate, UINT32 channels) {
        Release();
        m_fs = (sampleRate >= 8000.0f && sampleRate <= 384000.0f) ? sampleRate : 48000.0f;
        m_channels = channels >= 1 ? channels : 1;
        m_procCh = m_channels <= DSP_MAX_CHANNELS ? m_channels : DSP_MAX_CHANNELS;

        UINT32 delayFrames = static_cast<UINT32>(m_fs * DSP_MAX_DELAY_SEC) + 8;
        if (delayFrames > DSP_MAX_DELAY_FRAMES) delayFrames = DSP_MAX_DELAY_FRAMES;
        if (delayFrames < 4096) delayFrames = 4096;
        m_delayFrames = delayFrames;

        const size_t delayBytes = static_cast<size_t>(m_delayFrames) * m_procCh * sizeof(float);
        const size_t pitchBytes = static_cast<size_t>(DSP_PITCH_BUF) * m_procCh * sizeof(float);
        m_allocBytes = delayBytes + pitchBytes;
        m_pAlloc = static_cast<float*>(VirtualAlloc(nullptr, m_allocBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!m_pAlloc) {
            m_allocBytes = 0;
            m_delayFrames = 0;
            ComputeCoefficients();
            ResetState();
            return false;
        }
        VirtualLock(m_pAlloc, m_allocBytes);   // best effort: avoid page faults in the audio thread
        m_pDelay = m_pAlloc;
        m_pPitch = m_pAlloc + static_cast<size_t>(m_delayFrames) * m_procCh;

        // Pitch window: 40 ms grains (smooth for speech), bounded by the ring size.
        m_pitchWindow = m_fs * 0.040f;
        if (m_pitchWindow > static_cast<float>(DSP_PITCH_BUF - 64)) m_pitchWindow = static_cast<float>(DSP_PITCH_BUF - 64);

        ComputeCoefficients();
        ResetState();
        return true;
    }

    void Release() {
        if (m_pAlloc) {
            VirtualFree(m_pAlloc, 0, MEM_RELEASE);
            m_pAlloc = nullptr;
        }
        m_pDelay = nullptr;
        m_pPitch = nullptr;
        m_allocBytes = 0;
        m_delayFrames = 0;
    }

    // Clears all audio history (non-real-time: touches the whole buffer). Effects fade in again afterwards.
    void ResetState() {
        if (m_pAlloc && m_allocBytes) memset(m_pAlloc, 0, m_allocBytes);
        m_delayWrite = 0;
        m_pitchWrite = 0;
        m_fxMix = 0.0f;
        ResetLightState();
    }

    // True while effects are on or still fading out (the caller must keep calling Process()).
    bool IsActive() const { return m_fxMix > 0.0f; }

    float SampleRate() const { return m_fs; }
    UINT32 Channels() const { return m_channels; }

    // In-place processing of interleaved float audio. `buf` holds frames*Channels() samples
    // and must already be sanitized (no NaN/Inf).
    void Process(float* buf, UINT32 frames, const DspParams& p) {
        if (!buf || frames == 0) return;
        if (m_fxMix <= 0.0f) {
            if (!p.fxOn) return;   // fully bypassed: caller passes audio through untouched
            Activate(p);           // (re)activation: fresh state, fade in from dry
        }

        // ── block-rate parameter updates ──
        const float bassTarget = p.bassOn ? p.bassDb : 0.0f;
        const float blockCoef = 1.0f - expf(-static_cast<float>(frames) / (0.020f * m_fs));
        m_bassDbSm += (bassTarget - m_bassDbSm) * blockCoef;
        if (fabsf(bassTarget - m_bassDbSm) < 0.01f) m_bassDbSm = bassTarget;
        if (fabsf(m_bassDbSm - m_bassDbApplied) > 0.005f) {
            m_bassCoef.SetLowShelf(m_fs, 110.0, m_bassDbSm, 0.7071);
            m_bassDbApplied = m_bassDbSm;
        }
        const bool runBass = (m_bassDbSm > 0.01f);

        const float pitchRatio = powf(2.0f, p.pitchSemi / 12.0f);
        const bool  pitchWanted = p.pitchOn && fabsf(p.pitchSemi) >= 0.01f && m_pPitch;
        const double pitchStep = (1.0 - static_cast<double>(pitchRatio)) / m_pitchWindow;
        const double robotStep = 2.0 * DSP_PI * p.robotHz / m_fs;

        const float fxTarget    = p.fxOn ? 1.0f : 0.0f;
        const float pitchTarget = pitchWanted ? 1.0f : 0.0f;
        const float robotTarget = p.robotOn ? 1.0f : 0.0f;
        const float eqTarget    = p.eqOn ? 1.0f : 0.0f;
        const float gateThresh  = p.gateThresh;
        const float gateClose   = gateThresh * 0.6f;
        const float limThresh   = p.limThresh;
        const bool  delayReady  = p.delayOn && m_pDelay && m_delayFrames > 8;
        const float delayFb     = p.delayFb;
        if (!p.limOn) m_limEnv = 0.0f;

        const UINT32 ch = m_channels;
        const UINT32 pc = m_procCh;

        for (UINT32 f = 0; f < frames; ++f) {
            float* frame = buf + static_cast<size_t>(f) * ch;

            // Per-sample smoothers
            m_fxMix    = Approach(m_fxMix, fxTarget, m_mixCoef);
            m_pitchMix = Approach(m_pitchMix, pitchTarget, m_mixCoef);
            m_robotMix = Approach(m_robotMix, robotTarget, m_mixCoef);
            m_eqMix    = Approach(m_eqMix, eqTarget, m_mixCoef);
            m_gainSm  += (p.gain - m_gainSm) * m_paramCoef;
            m_distSm  += (p.dist - m_distSm) * m_paramCoef;
            m_clipSm  += (p.clip - m_clipSm) * m_paramCoef;
            m_delayTimeSm += (p.delayTime - m_delayTimeSm) * m_delayCoef;

            float dry[DSP_MAX_CHANNELS];
            float y[DSP_MAX_CHANNELS];
            float framePeak = 0.0f;
            for (UINT32 c = 0; c < pc; ++c) {
                dry[c] = frame[c];
                y[c] = frame[c];
                const float a = fabsf(frame[c]);
                if (a > framePeak) framePeak = a;
            }

            // 1. Noise gate (channel-linked, hysteresis + hold, fast open / smooth close)
            {
                const float released = m_gateEnv * m_gateEnvRel;
                m_gateEnv = (framePeak > released) ? framePeak : released;
                if (m_gateEnv >= gateThresh) {
                    m_gateOpen = true;
                    m_gateHold = m_gateHoldSamples;
                } else if (m_gateEnv < gateClose) {
                    if (m_gateHold > 0) --m_gateHold;
                    else m_gateOpen = false;
                }
                const float target = (!p.gateOn || m_gateOpen) ? 1.0f : 0.003f;
                const float coef = (target > m_gateGain) ? m_gateAtk : m_gateRel;
                m_gateGain += (target - m_gateGain) * coef;
                if (m_gateGain < 0.9999f) {
                    for (UINT32 c = 0; c < pc; ++c) y[c] *= m_gateGain;
                }
            }

            // 2. Pitch shifter (two crossfaded taps sliding through a delay line)
            if (m_pPitch) {
                double p1 = m_pitchPhase;
                double p2 = p1 + 0.5; if (p2 >= 1.0) p2 -= 1.0;
                const bool run = (m_pitchMix > 0.0f);
                float w1 = 0.0f;
                double d1 = 0.0, d2 = 0.0;
                if (run) {
                    const float s = static_cast<float>(sin(DSP_PI * p1));
                    w1 = s * s;
                    d1 = 4.0 + p1 * m_pitchWindow;
                    d2 = 4.0 + p2 * m_pitchWindow;
                }
                const double valid = static_cast<double>(m_pitchValid);
                for (UINT32 c = 0; c < pc; ++c) {
                    float* ring = m_pPitch + static_cast<size_t>(c) * DSP_PITCH_BUF;
                    ring[m_pitchWrite] = y[c];
                    if (run) {
                        // Taps reaching into history written before activation fall back to the dry sample.
                        const float t1 = (d1 + 2.0 < valid) ? ReadRing(ring, d1) : y[c];
                        const float t2 = (d2 + 2.0 < valid) ? ReadRing(ring, d2) : y[c];
                        const float wet = w1 * t1 + (1.0f - w1) * t2;
                        y[c] += (wet - y[c]) * m_pitchMix;
                    }
                }
                m_pitchWrite = (m_pitchWrite + 1) & DSP_PITCH_MASK;
                if (m_pitchValid < DSP_PITCH_BUF) ++m_pitchValid;
                if (run) {
                    m_pitchPhase += pitchStep;
                    m_pitchPhase -= floor(m_pitchPhase);
                }
            }

            // 3. Robot voice (ring modulator, level-compensated)
            if (m_robotMix > 0.0f) {
                const float mod = static_cast<float>(sin(m_robotPhase)) * 1.4142f;
                for (UINT32 c = 0; c < pc; ++c) y[c] += (y[c] * mod - y[c]) * m_robotMix;
                m_robotPhase += robotStep;
                if (m_robotPhase > 2.0 * DSP_PI) m_robotPhase -= 2.0 * DSP_PI;
            }

            // 4. Bass low-shelf (110 Hz)
            if (runBass) {
                for (UINT32 c = 0; c < pc; ++c) y[c] = m_bass[c].Run(m_bassCoef, y[c]);
            }

            // 5. Gain (gain²), 6. Distortion (ADAA tanh, continuous drive), 7. Clipping
            {
                const float gainMult = m_gainSm * m_gainSm;
                const float drive = 1.0f + (m_distSm - 1.0f) * 5.0f;
                float amt = (m_distSm - 1.0f) * 0.25f;
                if (amt < 0.0f) amt = 0.0f;
                if (amt > 1.0f) amt = 1.0f;
                const float clip = m_clipSm;
                for (UINT32 c = 0; c < pc; ++c) {
                    float s = y[c] * gainMult;
                    const double xin = static_cast<double>(s) * drive;
                    const double F = LnCosh(xin);
                    if (amt > 0.0f) {
                        const double dx = xin - m_adaaX[c];
                        double shaped = (fabs(dx) > 1e-6) ? (F - m_adaaF[c]) / dx
                                                          : tanh(0.5 * (xin + m_adaaX[c]));
                        float sh = tanhf(static_cast<float>(shaped) * 1.5f);
                        s += (sh - s) * amt;
                    }
                    m_adaaX[c] = xin;
                    m_adaaF[c] = F;
                    if (clip < 0.9999f) {
                        if (s > clip) s = clip;
                        else if (s < -clip) s = -clip;
                    }
                    y[c] = s;
                }
            }

            // 8. Telsiz: 24 dB/oct band-pass 380 Hz – 3 kHz + radio crunch
            if (m_eqMix > 0.0f) {
                for (UINT32 c = 0; c < pc; ++c) {
                    float v = m_eq[c][0].Run(m_eqHp, y[c]);
                    v = m_eq[c][1].Run(m_eqHp, v);
                    v = m_eq[c][2].Run(m_eqLp, v);
                    v = m_eq[c][3].Run(m_eqLp, v);
                    v = tanhf(v * 3.5f) * 0.70f;
                    y[c] += (v - y[c]) * m_eqMix;
                }
            }

            // 9. Delay (fractional, smoothed time, damped feedback). While disabled the line keeps
            //     recording the signal, so switching it on echoes recent speech instead of stale audio.
            if (delayReady) {
                double dFrames = static_cast<double>(m_delayTimeSm) * m_fs;
                if (dFrames < 1.0) dFrames = 1.0;
                if (dFrames > m_delayFrames - 2) dFrames = m_delayFrames - 2;
                const bool haveHistory = (dFrames + 2.0 < static_cast<double>(m_delayValid));
                double rp = static_cast<double>(m_delayWrite) - dFrames;
                if (rp < 0.0) rp += m_delayFrames;
                UINT32 i0 = static_cast<UINT32>(rp);
                const float fr = static_cast<float>(rp - i0);
                if (i0 >= m_delayFrames) i0 -= m_delayFrames;
                UINT32 i1 = i0 + 1;
                if (i1 >= m_delayFrames) i1 = 0;
                for (UINT32 c = 0; c < pc; ++c) {
                    float delayed = 0.0f;
                    if (haveHistory) {
                        const float a = m_pDelay[static_cast<size_t>(i0) * pc + c];
                        const float b = m_pDelay[static_cast<size_t>(i1) * pc + c];
                        delayed = a + (b - a) * fr;
                    }
                    m_fbLp[c] += (delayed - m_fbLp[c]) * m_fbLpCoef;
                    float mixed = y[c] + m_fbLp[c] * delayFb;
                    mixed = DspClamp(mixed, -1.0f, 1.0f);
                    m_pDelay[static_cast<size_t>(m_delayWrite) * pc + c] = mixed;
                    y[c] = mixed;
                }
            } else if (m_pDelay && m_delayFrames > 8) {
                for (UINT32 c = 0; c < pc; ++c) {
                    m_pDelay[static_cast<size_t>(m_delayWrite) * pc + c] = y[c];
                    m_fbLp[c] = 0.0f;
                }
            }
            if (m_pDelay && m_delayFrames > 8) {
                m_delayWrite = (m_delayWrite + 1 == m_delayFrames) ? 0 : m_delayWrite + 1;
                if (m_delayValid < m_delayFrames) ++m_delayValid;
            }

            // 10. Dry/wet fade for click-free power toggle
            for (UINT32 c = 0; c < pc; ++c) y[c] = dry[c] + (y[c] - dry[c]) * m_fxMix;

            // 11. Limiter = final ceiling (channel-linked, instant attack, smooth release). It sits after
            //     the echo and the fade, so neither delay build-up nor toggling can ever exceed it.
            if (p.limOn) {
                float pk = 0.0f;
                for (UINT32 c = 0; c < pc; ++c) {
                    const float a = fabsf(y[c]);
                    if (a > pk) pk = a;
                }
                const float released = m_limEnv * m_limRel;
                m_limEnv = (pk > released) ? pk : released;   // env >= pk always → |y·g| <= threshold
                if (m_limEnv > limThresh) {
                    const float g = limThresh / m_limEnv;
                    for (UINT32 c = 0; c < pc; ++c) y[c] *= g;
                }
            }

            // 12. Output safety
            for (UINT32 c = 0; c < pc; ++c) frame[c] = DspClamp(y[c], -1.0f, 1.0f);
        }
    }

private:
    // Real-time safe partial reset: filters, envelopes and history validity (no buffer memset).
    void ResetLightState() {
        m_pitchPhase = 0.0;
        m_robotPhase = 0.0;
        m_pitchValid = 0;
        m_delayValid = 0;
        for (UINT32 c = 0; c < DSP_MAX_CHANNELS; ++c) {
            m_bass[c] = BiquadState{};
            for (int k = 0; k < 4; ++k) m_eq[c][k] = BiquadState{};
            m_adaaX[c] = 0.0;
            m_adaaF[c] = LnCosh(0.0);
            m_fbLp[c] = 0.0f;
        }
        m_gateEnv = 0.0f;
        m_gateGain = 1.0f;
        m_gateOpen = true;
        m_gateHold = 0;
        m_limEnv = 0.0f;
    }

    void Activate(const DspParams& p) {
        ResetLightState();
        // Snap every smoother to its target: the dry→wet fade (m_fxMix) hides the switch.
        m_gainSm = p.gain;
        m_distSm = p.dist;
        m_clipSm = p.clip;
        m_delayTimeSm = p.delayTime;
        m_pitchMix = (p.pitchOn && fabsf(p.pitchSemi) >= 0.01f && m_pPitch) ? 1.0f : 0.0f;
        m_robotMix = p.robotOn ? 1.0f : 0.0f;
        m_eqMix = p.eqOn ? 1.0f : 0.0f;
        m_bassDbSm = p.bassOn ? p.bassDb : 0.0f;
        m_bassCoef.SetLowShelf(m_fs, 110.0, m_bassDbSm, 0.7071);
        m_bassDbApplied = m_bassDbSm;
    }

    static inline float Approach(float v, float target, float coef) {
        v += (target - v) * coef;
        if (fabsf(target - v) < 1e-4f) v = target;
        return v;
    }

    // 4-point Hermite interpolation `delay` samples behind the current write position.
    inline float ReadRing(const float* ring, double delay) const {
        double pos = static_cast<double>(m_pitchWrite) - delay;
        while (pos < 0.0) pos += DSP_PITCH_BUF;
        const UINT32 i = static_cast<UINT32>(pos);
        const float t = static_cast<float>(pos - i);
        const float xm1 = ring[(i - 1) & DSP_PITCH_MASK];
        const float x0  = ring[i & DSP_PITCH_MASK];
        const float x1  = ring[(i + 1) & DSP_PITCH_MASK];
        const float x2  = ring[(i + 2) & DSP_PITCH_MASK];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }

    void ComputeCoefficients() {
        const float fs = m_fs;
        auto tc = [fs](float seconds) { return 1.0f - expf(-1.0f / (seconds * fs)); };
        m_paramCoef  = tc(0.010f);                 // 10 ms parameter de-zipper
        m_mixCoef    = tc(0.008f);                 // 8 ms crossfades
        m_delayCoef  = tc(0.060f);                 // 60 ms delay-time glide
        m_gateAtk    = tc(0.001f);
        m_gateRel    = tc(0.050f);
        m_gateEnvRel = expf(-1.0f / (0.015f * fs));
        m_gateHoldSamples = static_cast<UINT32>(0.060f * fs);
        m_limRel     = expf(-1.0f / (0.080f * fs));
        m_fbLpCoef   = 1.0f - expf(-2.0f * static_cast<float>(DSP_PI) * 5000.0f / fs);
        const double nyq = fs * 0.45;
        m_eqHp.SetHighPass(fs, 380.0, 0.7071);
        m_eqLp.SetLowPass(fs, (3000.0 < nyq) ? 3000.0 : nyq, 0.7071);
        m_bassCoef.SetLowShelf(fs, 110.0, 0.0, 0.7071);
        m_bassDbApplied = 0.0f;
    }

    // Format
    float  m_fs = 48000.0f;
    UINT32 m_channels = 1;
    UINT32 m_procCh = 1;

    // Buffers (one VirtualAlloc block: delay line followed by pitch rings)
    float* m_pAlloc = nullptr;
    size_t m_allocBytes = 0;
    float* m_pDelay = nullptr;
    UINT32 m_delayFrames = 0;
    UINT32 m_delayWrite = 0;
    float* m_pPitch = nullptr;
    UINT32 m_pitchWrite = 0;
    double m_pitchPhase = 0.0;
    float  m_pitchWindow = 1920.0f;
    double m_robotPhase = 0.0;

    UINT32 m_pitchValid = 0;
    UINT32 m_delayValid = 0;

    // Smoothed parameters
    float m_fxMix = 0.0f, m_pitchMix = 0.0f, m_robotMix = 0.0f, m_eqMix = 0.0f;
    float m_gainSm = 1.0f, m_distSm = 1.0f, m_clipSm = 1.0f, m_delayTimeSm = 0.3f;
    float m_bassDbSm = 0.0f, m_bassDbApplied = 0.0f;

    // Coefficients
    float m_paramCoef = 0.0f, m_mixCoef = 0.0f, m_delayCoef = 0.0f;
    float m_gateAtk = 0.0f, m_gateRel = 0.0f, m_gateEnvRel = 0.0f;
    UINT32 m_gateHoldSamples = 0;
    float m_limRel = 0.0f, m_fbLpCoef = 0.0f;
    Biquad m_bassCoef, m_eqHp, m_eqLp;

    // Per-channel state
    BiquadState m_bass[DSP_MAX_CHANNELS];
    BiquadState m_eq[DSP_MAX_CHANNELS][4];
    double m_adaaX[DSP_MAX_CHANNELS] = {};
    double m_adaaF[DSP_MAX_CHANNELS] = {};
    float  m_fbLp[DSP_MAX_CHANNELS] = {};

    // Envelopes
    float  m_gateEnv = 0.0f, m_gateGain = 1.0f;
    bool   m_gateOpen = true;
    UINT32 m_gateHold = 0;
    float  m_limEnv = 0.0f;
};

} // namespace notbas
