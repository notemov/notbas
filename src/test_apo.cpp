// notbas v3 test suite
//   Part A — COM / APO contract (factory, interfaces, aggregation, format negotiation)
//   Part B — APOProcess integration through shared state (C:\ProgramData\NotBas\state.bin)
//   Part C — Offline DSP quality tests on notbas::NotBasDsp (pitch, robot, clicks, limiter, aliasing ...)
//   Part D — Real-time performance budget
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
#include <functional>

#include "shared_state.h"
#include "notbas_dsp.h"

#pragma comment(lib, "audiomediatypecrt.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

extern "C" HRESULT WINAPI CreateAudioMediaType(
    const WAVEFORMATEX* pAudioFormat,
    UINT32 cbAudioFormatSize,
    IAudioMediaType** ppIAudioMediaType);

static int g_failures = 0;
static int g_passes = 0;

#define CHECK(cond, ...) do { \
    if (cond) { ++g_passes; } \
    else { ++g_failures; printf("  FAIL [%s:%d] ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

static void Section(const char* name) { printf("\n== %s ==\n", name); }

static const double PI = 3.14159265358979323846;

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
    for (float x : v) p = fmaxf(p, fabsf(x));
    return p;
}

static void FillSine(std::vector<float>& buf, UINT32 frames, UINT16 ch, float freq, float amp, float sr = 48000.0f, UINT32 startFrame = 0) {
    for (UINT32 f = 0; f < frames; ++f) {
        float s = amp * sinf(2.0f * 3.14159265f * freq * (startFrame + f) / sr);
        for (UINT16 c = 0; c < ch; ++c) buf[static_cast<size_t>(f) * ch + c] = s;
    }
}

// Amplitude of a sinusoid at `freq` in channel `ch` (Hann-windowed Goertzel).
static double ToneAmplitude(const std::vector<float>& x, size_t start, size_t n, UINT32 chs, UINT32 ch, double freq, double fs) {
    const double w = 2.0 * PI * freq / fs;
    const double c = 2.0 * cos(w);
    double s1 = 0.0, s2 = 0.0, wsum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double win = 0.5 - 0.5 * cos(2.0 * PI * i / (n - 1));
        wsum += win;
        const double v = x[(start + i) * chs + ch] * win;
        const double s = v + c * s1 - s2;
        s2 = s1;
        s1 = s;
    }
    const double power = s1 * s1 + s2 * s2 - c * s1 * s2;
    return 2.0 * sqrt(fmax(power, 0.0)) / wsum;
}

// RMS energy of the band [f0-bw, f0+bw] estimated by summing Goertzel bins.
static double BandEnergy(const std::vector<float>& x, size_t start, size_t n, UINT32 chs, double f0, double bw, double fs) {
    double e = 0.0;
    for (double f = f0 - bw; f <= f0 + bw; f += 2.0) {
        const double a = ToneAmplitude(x, start, n, chs, 0, f, fs);
        e += a * a;
    }
    return e;
}

// Runs `seconds` of audio through a NotBasDsp in 10 ms blocks. `gen(frame)` returns the input sample.
struct OfflineRun {
    std::vector<float> in, out;
};

static OfflineRun RenderDsp(notbas::NotBasDsp& dsp, float fs, UINT32 ch, double seconds,
                            const std::function<float(size_t)>& gen,
                            const std::function<void(size_t, notbas::DspParams&)>& paramsAt) {
    OfflineRun r;
    const size_t total = static_cast<size_t>(seconds * fs);
    const UINT32 block = static_cast<UINT32>(fs / 100.0f);
    r.in.resize(total * ch);
    r.out.resize(total * ch);
    for (size_t f = 0; f < total; ++f) {
        const float s = gen(f);
        for (UINT32 c = 0; c < ch; ++c) r.in[f * ch + c] = s;
    }
    r.out = r.in;
    for (size_t f = 0; f < total; f += block) {
        const UINT32 n = static_cast<UINT32>((total - f < block) ? (total - f) : block);
        notbas::DspParams p;
        paramsAt(f, p);
        if (p.fxOn || dsp.IsActive()) dsp.Process(&r.out[f * ch], n, p);
    }
    return r;
}

static float MaxStep(const std::vector<float>& v, UINT32 ch, size_t fromFrame, size_t toFrame) {
    float m = 0.0f;
    for (size_t f = fromFrame + 1; f < toFrame; ++f) m = fmaxf(m, fabsf(v[f * ch] - v[(f - 1) * ch]));
    return m;
}

// ─────────────────────────────────────────────────────────────────────────────
// Part C/D — offline DSP tests (no COM, no shared memory needed)
// ─────────────────────────────────────────────────────────────────────────────
static void RunDspTests() {
    const float fs = 48000.0f;

    Section("DSP: Pitch shifter (+12 / -12 / +7 semitones)");
    {
        struct Case { float semi; double inHz; double outHz; };
        const Case cases[] = { { 12.0f, 220.0, 440.0 }, { -12.0f, 440.0, 220.0 }, { 7.0f, 200.0, 200.0 * pow(2.0, 7.0 / 12.0) } };
        for (const auto& cs : cases) {
            notbas::NotBasDsp dsp;
            dsp.Prepare(fs, 1);
            auto r = RenderDsp(dsp, fs, 1, 1.0,
                [&](size_t f) { return 0.3f * static_cast<float>(sin(2.0 * PI * cs.inHz * f / fs)); },
                [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.pitchOn = true; p.pitchSemi = cs.semi; });
            const double eTarget = BandEnergy(r.out, 24000, 24000, 1, cs.outHz, 36.0, fs);
            const double eOrig   = BandEnergy(r.out, 24000, 24000, 1, cs.inHz, 36.0, fs);
            const double ratio = eTarget / fmax(eOrig, 1e-12);
            printf("  pitch %+5.1f st: %6.1f Hz -> %6.1f Hz  energy ratio target/original = %.1f\n", cs.semi, cs.inHz, cs.outHz, ratio);
            CHECK(ratio > 20.0, "pitch %+.0f st did not move energy to %.1f Hz (ratio %.2f)", cs.semi, cs.outHz, ratio);
            CHECK(ComputePeak(r.out) <= 1.0f, "pitch output out of range");
        }
    }

    Section("DSP: Pitch 0 st is transparent (no comb filtering)");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 2);
        auto r = RenderDsp(dsp, fs, 2, 0.3,
            [&](size_t f) { return 0.25f * static_cast<float>(sin(2.0 * PI * 1234.0 * f / fs)); },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.pitchOn = true; p.pitchSemi = 0.0f; });
        float maxDiff = 0.0f;
        for (size_t i = 0; i < r.in.size(); ++i) maxDiff = fmaxf(maxDiff, fabsf(r.in[i] - r.out[i]));
        CHECK(maxDiff < 1e-6f, "pitch 0 st altered the signal (max diff %.2e)", maxDiff);
    }

    Section("DSP: Robot voice (ring modulator)");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 1);
        auto r = RenderDsp(dsp, fs, 1, 1.0,
            [&](size_t f) { return 0.3f * static_cast<float>(sin(2.0 * PI * 400.0 * f / fs)); },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.robotOn = true; p.robotHz = 60.0f; });
        const double side = ToneAmplitude(r.out, 24000, 24000, 1, 0, 340.0, fs) + ToneAmplitude(r.out, 24000, 24000, 1, 0, 460.0, fs);
        const double carrier = ToneAmplitude(r.out, 24000, 24000, 1, 0, 400.0, fs);
        printf("  sidebands 340+460 Hz = %.4f, carrier 400 Hz = %.5f\n", side, carrier);
        CHECK(side > 0.2 && carrier < side * 0.05, "robot ring modulation incorrect (side %.4f carrier %.4f)", side, carrier);
    }

    Section("DSP: Click-free gain slider jump (x1 -> x25)");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 1);
        const size_t jump = 9600;
        auto r = RenderDsp(dsp, fs, 1, 0.4,
            [&](size_t f) { return 0.02f * static_cast<float>(sin(2.0 * PI * 100.0 * f / fs + 0.7)); },
            [&](size_t f, notbas::DspParams& p) { p.fxOn = true; p.gain = (f < jump) ? 1.0f : 5.0f; });
        const float step = MaxStep(r.out, 1, jump - 10, jump + 4800);
        const float ideal = static_cast<float>(2.0 * PI * 100.0 * 0.5 / fs);
        printf("  max sample step %.5f (steady-state slope %.5f)\n", step, ideal);
        CHECK(step < ideal * 1.8f, "gain jump produced a click (step %.4f)", step);
        const float settled = ComputePeak(std::vector<float>(r.out.end() - 4800, r.out.end()));
        CHECK(fabsf(settled - 0.5f) < 0.01f, "gain did not settle to x25 (peak %.4f)", settled);
    }

    Section("DSP: Click-free power toggle (F6) fade in/out");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 1);
        auto r = RenderDsp(dsp, fs, 1, 0.6,
            [&](size_t f) { return 0.05f * static_cast<float>(sin(2.0 * PI * 100.0 * f / fs)); },
            [&](size_t f, notbas::DspParams& p) { p.gain = 3.0f; p.fxOn = (f >= 4800 && f < 19200); });
        const float stepOn  = MaxStep(r.out, 1, 4790, 9600);
        const float stepOff = MaxStep(r.out, 1, 19190, 24000);
        const float ideal = static_cast<float>(2.0 * PI * 100.0 * 0.45 / fs);
        printf("  toggle-on step %.5f, toggle-off step %.5f (steady slope %.5f)\n", stepOn, stepOff, ideal);
        CHECK(stepOn < ideal * 1.8f && stepOff < ideal * 1.8f, "power toggle clicks (on %.4f off %.4f)", stepOn, stepOff);
        CHECK(!dsp.IsActive(), "engine did not return to full bypass after fading out");
        float tailDiff = 0.0f;
        for (size_t f = 26400; f < r.in.size(); ++f) tailDiff = fmaxf(tailDiff, fabsf(r.in[f] - r.out[f]));
        CHECK(tailDiff == 0.0f, "bypass after fade-out is not bit-exact");
    }

    Section("DSP: Limiter never overshoots (sample-accurate, linked)");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 2);
        unsigned int seed = 12345;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return ((seed >> 8) & 0xFFFF) / 32768.0f - 1.0f; };
        auto r = RenderDsp(dsp, fs, 2, 2.0,
            [&](size_t f) { float burst = ((f / 2400) % 3 == 0) ? 0.6f : 0.05f; return burst * rnd(); },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.gain = 4.0f; p.limOn = true; p.limThresh = 0.5f; });
        const float pk = ComputePeak(r.out);   // includes the activation fade-in: the ceiling holds there too
        printf("  output peak %.6f (threshold 0.5)\n", pk);
        CHECK(pk <= 0.5f + 1e-5f, "limiter overshoot %.6f", pk);
        CHECK(pk > 0.45f, "limiter too conservative %.6f", pk);
    }

    Section("DSP: Noise gate closes on hiss, opens within 3 ms");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 1);
        const size_t onset = 24000;
        auto r = RenderDsp(dsp, fs, 1, 0.7,
            [&](size_t f) {
                if (f < onset) return 0.002f * static_cast<float>(sin(2.0 * PI * 3000.0 * f / fs));
                return 0.3f * static_cast<float>(sin(2.0 * PI * 500.0 * f / fs));
            },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.gateOn = true; p.gateThresh = 0.02f; });
        float hiss = 0.0f;
        for (size_t f = onset - 4800; f < onset; ++f) hiss = fmaxf(hiss, fabsf(r.out[f]));
        float early = 0.0f;
        for (size_t f = onset + 144; f < onset + 240; ++f) early = fmaxf(early, fabsf(r.out[f]));
        printf("  hiss residual %.6f, level 3-5 ms after onset %.4f\n", hiss, early);
        CHECK(hiss < 0.0001f, "gate did not close on hiss (%.6f)", hiss);
        CHECK(early > 0.27f, "gate opened too slowly (%.4f)", early);
    }

    Section("DSP: Telsiz band-pass shapes 100 Hz / 1 kHz / 10 kHz");
    {
        auto levelAt = [&](double hz) {
            notbas::NotBasDsp dsp;
            dsp.Prepare(fs, 1);
            auto r = RenderDsp(dsp, fs, 1, 0.5,
                [&](size_t f) { return 0.01f * static_cast<float>(sin(2.0 * PI * hz * f / fs)); },
                [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.eqOn = true; });
            return ToneAmplitude(r.out, 12000, 12000, 1, 0, hz, fs);
        };
        const double lo = levelAt(100.0), mid = levelAt(1000.0), hi = levelAt(10000.0);
        printf("  100 Hz %.5f | 1 kHz %.5f | 10 kHz %.5f\n", lo, mid, hi);
        CHECK(mid > lo * 15.0 && mid > hi * 15.0, "telsiz band-pass too weak (lo %.5f mid %.5f hi %.5f)", lo, mid, hi);
    }

    Section("DSP: Distortion anti-aliasing (ADAA vs naive tanh)");
    {
        const double f0 = 4400.0;
        const float dist = 40.0f;
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 1);
        auto r = RenderDsp(dsp, fs, 1, 0.5,
            [&](size_t f) { return 0.5f * static_cast<float>(sin(2.0 * PI * f0 * f / fs)); },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.dist = dist; });
        std::vector<float> naive(r.in.size());
        const float drive = 1.0f + (dist - 1.0f) * 5.0f;
        for (size_t i = 0; i < naive.size(); ++i) naive[i] = tanhf(tanhf(r.in[i] * drive) * 1.5f);
        // Aliases of the 9th (39.6 kHz) and 11th (48.4 kHz) harmonics fold to 8.4 kHz and 400 Hz.
        const double aAdaa  = ToneAmplitude(r.out, 4800, 19200, 1, 0, 400.0, fs) + ToneAmplitude(r.out, 4800, 19200, 1, 0, 8400.0, fs);
        const double aNaive = ToneAmplitude(naive, 4800, 19200, 1, 0, 400.0, fs) + ToneAmplitude(naive, 4800, 19200, 1, 0, 8400.0, fs);
        printf("  alias energy: ADAA %.5f vs naive %.5f (%.1f dB less)\n", aAdaa, aNaive, 20.0 * log10(aNaive / fmax(aAdaa, 1e-9)));
        CHECK(aAdaa < aNaive * 0.5, "ADAA did not reduce aliasing (adaa %.5f naive %.5f)", aAdaa, aNaive);
    }

    Section("DSP: No ghost echo from stale delay history after re-enable");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 1);
        // Phase 1: loud speech-like tone with delay, then effects off (engine fades to bypass).
        auto r1 = RenderDsp(dsp, fs, 1, 0.5,
            [&](size_t f) { return 0.5f * static_cast<float>(sin(2.0 * PI * 300.0 * f / fs)); },
            [&](size_t f, notbas::DspParams& p) { p.fxOn = (f < 12000); p.delayOn = true; p.delayTime = 0.3f; p.delayFb = 0.6f; });
        CHECK(!dsp.IsActive(), "engine should be bypassed");
        // Phase 2: silence with effects on again — must stay silent (no echo of phase 1).
        auto r2 = RenderDsp(dsp, fs, 1, 0.5,
            [&](size_t) { return 0.0f; },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.delayOn = true; p.delayTime = 0.3f; p.delayFb = 0.6f; });
        const float ghost = ComputePeak(r2.out);
        CHECK(ghost < 1e-6f, "stale delay history leaked (peak %.5f)", ghost);
    }

    Section("DSP: Limiter is the final ceiling (delay build-up cannot exceed it)");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 1);
        auto r = RenderDsp(dsp, fs, 1, 1.5,
            [&](size_t f) { return 0.45f * static_cast<float>(sin(2.0 * PI * 330.0 * f / fs)); },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.delayOn = true; p.delayTime = 0.1f; p.delayFb = 0.9f; p.limOn = true; p.limThresh = 0.6f; });
        const float pk = ComputePeak(r.out);
        CHECK(pk <= 0.6f + 1e-5f, "delay build-up exceeded the limiter ceiling (%.5f)", pk);
    }

    Section("DSP: Delay echoes with damped feedback");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 2);
        auto r = RenderDsp(dsp, fs, 2, 1.0,
            [&](size_t f) { return (f < 4800) ? 0.4f * static_cast<float>(sin(2.0 * PI * 440.0 * f / fs)) : 0.0f; },
            [&](size_t, notbas::DspParams& p) { p.fxOn = true; p.delayOn = true; p.delayTime = 0.25f; p.delayFb = 0.5f; });
        float e1 = 0.0f, e2 = 0.0f;
        for (size_t f = 12000; f < 16800; ++f) e1 = fmaxf(e1, fabsf(r.out[f * 2]));
        for (size_t f = 24000; f < 28800; ++f) e2 = fmaxf(e2, fabsf(r.out[f * 2]));
        printf("  echo 1 %.4f, echo 2 %.4f\n", e1, e2);
        CHECK(fabsf(e1 - 0.2f) < 0.02f && fabsf(e2 - 0.1f) < 0.015f, "delay echo levels wrong (%.4f, %.4f)", e1, e2);
    }

    Section("DSP: Formats (44.1k mono, 96k 4ch, 192k stereo, 10ch passthrough of extra channels)");
    {
        const float rates[] = { 44100.0f, 96000.0f, 192000.0f };
        const UINT32 chans[] = { 1, 4, 2 };
        for (int k = 0; k < 3; ++k) {
            notbas::NotBasDsp dsp;
            CHECK(dsp.Prepare(rates[k], chans[k]), "prepare failed %.0f/%u", rates[k], chans[k]);
            auto r = RenderDsp(dsp, rates[k], chans[k], 0.5,
                [&](size_t f) { return 0.1f * static_cast<float>(sin(2.0 * PI * 150.0 * f / rates[k])); },
                [&](size_t, notbas::DspParams& p) {
                    p.fxOn = true; p.gain = 1.5f; p.bassOn = true; p.bassDb = 12.0f; p.pitchOn = true; p.pitchSemi = -5.0f;
                    p.eqOn = true; p.limOn = true; p.limThresh = 0.9f; p.delayOn = true; p.delayTime = 0.2f; p.delayFb = 0.3f; p.robotOn = true; });
            bool finite = true;
            for (float v : r.out) if (!(v == v) || fabsf(v) > 1.0f) finite = false;
            CHECK(finite && ComputePeak(r.out) > 0.01f, "format %.0f Hz / %u ch produced invalid output", rates[k], chans[k]);
        }
        notbas::NotBasDsp dsp10;
        dsp10.Prepare(fs, 10);
        std::vector<float> buf(480 * 10);
        for (int b = 0; b < 20; ++b) {
            for (size_t i = 0; i < buf.size(); ++i) buf[i] = ((i % 10) >= 8) ? 0.123f : 0.05f;
            notbas::DspParams p; p.fxOn = true; p.gain = 3.0f;
            dsp10.Process(buf.data(), 480, p);
        }
        CHECK(fabsf(buf[8] - 0.123f) < 1e-7f && fabsf(buf[9] - 0.123f) < 1e-7f, "channels beyond 8 were modified");
        CHECK(fabsf(buf[0] - 0.45f) < 0.005f, "first channels not processed (%.4f)", buf[0]);
    }

    Section("PERF: Full chain real-time budget (48 kHz stereo, every effect on)");
    {
        notbas::NotBasDsp dsp;
        dsp.Prepare(fs, 2);
        std::vector<float> block(480 * 2);
        notbas::DspParams p;
        p.fxOn = true; p.gain = 2.0f; p.dist = 8.0f; p.clip = 0.8f; p.limOn = true; p.gateOn = true; p.gateThresh = 0.001f;
        p.delayOn = true; p.eqOn = true; p.bassOn = true; p.bassDb = 10.0f; p.pitchOn = true; p.pitchSemi = -4.0f; p.robotOn = true;
        LARGE_INTEGER q0{}, q1{}, qf{};
        QueryPerformanceFrequency(&qf);
        QueryPerformanceCounter(&q0);
        const int blocks = 1000;   // 10 seconds of audio
        for (int b = 0; b < blocks; ++b) {
            FillSine(block, 480, 2, 220.0f, 0.3f, fs, b * 480);
            dsp.Process(block.data(), 480, p);
        }
        QueryPerformanceCounter(&q1);
        const double secs = static_cast<double>(q1.QuadPart - q0.QuadPart) / qf.QuadPart;
        const double load = 100.0 * secs / 10.0;
        printf("  10 s of audio processed in %.1f ms -> %.2f%% of one core (%.0fx faster than real time)\n", secs * 1000.0, load, 10.0 / secs);
        CHECK(load < 10.0, "DSP too slow: %.2f%% of real time", load);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Part A/B — COM contract + APOProcess integration
// ─────────────────────────────────────────────────────────────────────────────
static int RunComTests() {
    bool createdTempState = false;
    bool createdTempDir = false;
    if (GetFileAttributesW(NOTBAS_DATA_DIR) == INVALID_FILE_ATTRIBUTES) {
        if (CreateDirectoryW(NOTBAS_DATA_DIR, nullptr)) createdTempDir = true;
    }
    HANDLE hStateFile = INVALID_HANDLE_VALUE;
    HANDLE hMap = nullptr;
    NotBasSharedState* pShared = nullptr;
    std::vector<BYTE> backupBytes;

    if (GetFileAttributesW(NOTBAS_STATE_FILE) == INVALID_FILE_ATTRIBUTES) {
        hStateFile = CreateFileW(NOTBAS_STATE_FILE, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hStateFile != INVALID_HANDLE_VALUE) {
            createdTempState = true;
            std::vector<BYTE> init(NOTBAS_STATE_FILE_SIZE, 0);
            InitDefaultNotBasState(reinterpret_cast<NotBasSharedState*>(init.data()));
            DWORD w = 0;
            WriteFile(hStateFile, init.data(), static_cast<DWORD>(init.size()), &w, nullptr);
        }
    } else {
        hStateFile = CreateFileW(NOTBAS_STATE_FILE, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }

    if (hStateFile != INVALID_HANDLE_VALUE) {
        hMap = CreateFileMappingW(hStateFile, nullptr, PAGE_READWRITE, 0, sizeof(NotBasSharedState), nullptr);
        if (hMap) {
            pShared = static_cast<NotBasSharedState*>(MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(NotBasSharedState)));
            if (pShared && !createdTempState) {
                backupBytes.assign(reinterpret_cast<BYTE*>(pShared), reinterpret_cast<BYTE*>(pShared) + sizeof(NotBasSharedState));
            }
        }
    }

    auto cleanupState = [&]() {
        if (pShared) {
            if (!backupBytes.empty()) memcpy(pShared, backupBytes.data(), backupBytes.size());
            UnmapViewOfFile(pShared);
            pShared = nullptr;
        }
        if (hMap) { CloseHandle(hMap); hMap = nullptr; }
        if (hStateFile != INVALID_HANDLE_VALUE) { CloseHandle(hStateFile); hStateFile = INVALID_HANDLE_VALUE; }
        if (createdTempState) DeleteFileW(NOTBAS_STATE_FILE);
        if (createdTempDir) RemoveDirectoryW(NOTBAS_DATA_DIR);
    };

    Section("COM: factory, interfaces, registration");
    HMODULE hDll = LoadLibraryW(L"notbas_apo.dll");
    if (!hDll) {
        printf("  FAIL: Could not load notbas_apo.dll (err=%lu)\n", GetLastError());
        cleanupState();
        return 1;
    }
    using FnGetClass = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
    FnGetClass pGetClass = reinterpret_cast<FnGetClass>(GetProcAddress(hDll, "DllGetClassObject"));
    CHECK(pGetClass != nullptr, "DllGetClassObject missing");
    CHECK(GetProcAddress(hDll, "DllRegisterServer") && GetProcAddress(hDll, "DllUnregisterServer") && GetProcAddress(hDll, "DllCanUnloadNow"),
          "COM server exports missing");
    if (!pGetClass) { cleanupState(); return 1; }

    IClassFactory* pFactory = nullptr;
    HRESULT hr = pGetClass(CLSID_NotBasAPO, IID_PPV_ARGS(&pFactory));
    CHECK(SUCCEEDED(hr) && pFactory, "DllGetClassObject hr=0x%08lX", hr);
    IClassFactory* pBadFactory = nullptr;
    CHECK(pGetClass(IID_IUnknown, IID_PPV_ARGS(&pBadFactory)) == CLASS_E_CLASSNOTAVAILABLE, "foreign CLSID accepted");
    if (!pFactory) { cleanupState(); return 1; }

    IAudioProcessingObject* pApo = nullptr;
    hr = pFactory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&pApo));
    pFactory->Release();
    CHECK(SUCCEEDED(hr) && pApo, "CreateInstance hr=0x%08lX", hr);
    if (!pApo) { cleanupState(); return 1; }

    IAudioProcessingObjectRT* pRT = nullptr;
    IAudioProcessingObjectConfiguration* pCfg = nullptr;
    IAudioSystemEffects3* pSysFx3 = nullptr;
    const bool ifaces = SUCCEEDED(pApo->QueryInterface(__uuidof(IAudioProcessingObjectRT), reinterpret_cast<void**>(&pRT))) &&
                        SUCCEEDED(pApo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration), reinterpret_cast<void**>(&pCfg))) &&
                        SUCCEEDED(pApo->QueryInterface(__uuidof(IAudioSystemEffects3), reinterpret_cast<void**>(&pSysFx3)));
    CHECK(ifaces, "Required APO interfaces (including IAudioSystemEffects3) missing");
    if (!ifaces) { cleanupState(); return 1; }

    APO_REG_PROPERTIES* pProps = nullptr;
    hr = pApo->GetRegistrationProperties(&pProps);
    CHECK(SUCCEEDED(hr) && pProps && IsEqualCLSID(pProps->clsid, CLSID_NotBasAPO), "GetRegistrationProperties hr=0x%08lX", hr);
    if (pProps) {
        CHECK(pProps->u32MajorVersion == NOTBAS_VER_MAJOR, "APO major version %u", pProps->u32MajorVersion);
        CoTaskMemFree(pProps);
    }

    APOInitSystemEffects3 init3{};
    init3.APOInit.cbSize = sizeof(init3);
    init3.APOInit.clsid = CLSID_NotBasAPO;
    init3.AudioProcessingMode = AUDIO_SIGNALPROCESSINGMODE_COMMUNICATIONS;
    hr = pApo->Initialize(sizeof(init3), reinterpret_cast<BYTE*>(&init3));
    CHECK(SUCCEEDED(hr), "Initialize(APOInitSystemEffects3) hr=0x%08lX", hr);
    CHECK(pApo->Initialize(sizeof(init3), reinterpret_cast<BYTE*>(&init3)) == APOERR_ALREADY_INITIALIZED, "double Initialize accepted");

    AUDIO_SYSTEMEFFECT* pFxList = nullptr;
    UINT cFx = 0;
    hr = pSysFx3->GetControllableSystemEffectsList(&pFxList, &cFx, nullptr);
    CHECK(SUCCEEDED(hr) && cFx == 1 && pFxList && IsEqualCLSID(pFxList[0].id, CLSID_NotBasAPO), "GetControllableSystemEffectsList hr=0x%08lX count=%u", hr, cFx);
    if (pFxList) CoTaskMemFree(pFxList);

    Section("COM: format negotiation");
    IAudioMediaType* pFmt = MakeFloatType(48000, 2);
    CHECK(pFmt != nullptr, "CreateAudioMediaType failed");
    if (!pFmt) { cleanupState(); return 1; }
    IAudioMediaType* pSupIn = nullptr;
    IAudioMediaType* pSupOut = nullptr;
    HRESULT hrIn = pApo->IsInputFormatSupported(pFmt, pFmt, &pSupIn);
    HRESULT hrOut = pApo->IsOutputFormatSupported(pFmt, pFmt, &pSupOut);
    if (pSupIn) pSupIn->Release();
    if (pSupOut) pSupOut->Release();
    CHECK(SUCCEEDED(hrIn) && SUCCEEDED(hrOut), "Format check hrIn=0x%08lX hrOut=0x%08lX", hrIn, hrOut);

    Section("APOProcess: passthrough, silence, effects via shared state");
    constexpr UINT32 FRAMES = 480;
    std::vector<float> inBuf(FRAMES * 2, 0.0f);
    std::vector<float> outBuf(FRAMES * 2, 0.0f);

    APO_CONNECTION_DESCRIPTOR inDesc{ APO_CONNECTION_BUFFER_TYPE_EXTERNAL, reinterpret_cast<UINT_PTR>(inBuf.data()), FRAMES, pFmt, APO_CONNECTION_DESCRIPTOR_SIGNATURE };
    APO_CONNECTION_DESCRIPTOR outDesc{ APO_CONNECTION_BUFFER_TYPE_EXTERNAL, reinterpret_cast<UINT_PTR>(outBuf.data()), FRAMES, pFmt, APO_CONNECTION_DESCRIPTOR_SIGNATURE };
    APO_CONNECTION_DESCRIPTOR* pInDescArr[1] = { &inDesc };
    APO_CONNECTION_DESCRIPTOR* pOutDescArr[1] = { &outDesc };

    hr = pCfg->LockForProcess(1, pInDescArr, 1, pOutDescArr);
    CHECK(SUCCEEDED(hr), "LockForProcess hr=0x%08lX", hr);
    if (FAILED(hr)) { cleanupState(); return 1; }

    APO_CONNECTION_PROPERTY inProp{ reinterpret_cast<UINT_PTR>(inBuf.data()), FRAMES, BUFFER_VALID, APO_CONNECTION_PROPERTY_SIGNATURE };
    APO_CONNECTION_PROPERTY outProp{ reinterpret_cast<UINT_PTR>(outBuf.data()), 0, BUFFER_INVALID, APO_CONNECTION_PROPERTY_SIGNATURE };
    APO_CONNECTION_PROPERTY* pInPropArr[1] = { &inProp };
    APO_CONNECTION_PROPERTY* pOutPropArr[1] = { &outProp };
    auto process = [&](int blocks) { for (int b = 0; b < blocks; ++b) pRT->APOProcess(1, pInPropArr, 1, pOutPropArr); };

    CHECK(pShared != nullptr, "Shared memory missing (run from an account that can write C:\\ProgramData\\NotBas)");
    if (!pShared) { cleanupState(); return 1; }

    InitDefaultNotBasState(pShared);
    FillSine(inBuf, FRAMES, 2, 100.0f, 0.1f);
    process(1);
    float maxDiff = 0.0f;
    for (size_t i = 0; i < inBuf.size(); ++i) maxDiff = fmaxf(maxDiff, fabsf(inBuf[i] - outBuf[i]));
    CHECK(maxDiff < 1e-7f && outProp.u32BufferFlags == BUFFER_VALID, "passthrough mismatch (%.2e)", maxDiff);

    inProp.u32BufferFlags = BUFFER_SILENT;
    process(1);
    CHECK(outProp.u32BufferFlags == BUFFER_SILENT, "silent flag mismatch");
    inProp.u32BufferFlags = BUFFER_VALID;

    // Gain (gain^2) — after the 10 ms parameter smoother settles
    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->gain = 3.0f;
    FillSine(inBuf, FRAMES, 2, 440.0f, 0.05f);
    process(8);
    CHECK(fabsf(ComputePeak(outBuf) - 0.45f) < 0.01f, "gain failed (peak %.4f)", ComputePeak(outBuf));

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->bass_boost_enabled = 1;
    pShared->bass_boost_db = 18.0f;
    FillSine(inBuf, FRAMES, 2, 60.0f, 0.05f);
    process(20);
    // 110 Hz shelf, +18 dB: about +15 dB at 60 Hz → 0.05 becomes ~0.29
    CHECK(ComputePeak(outBuf) > 0.25f, "bass boost failed (peak %.4f)", ComputePeak(outBuf));

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->gain = 10.0f;
    pShared->distortion = 20.0f;
    pShared->clipping = 0.6f;
    pShared->limiter_enabled = 1;
    pShared->limiter_threshold = 0.4f;
    FillSine(inBuf, FRAMES, 2, 220.0f, 0.2f);
    process(8);
    float limPeak = ComputePeak(outBuf);
    CHECK(limPeak <= 0.4001f && limPeak > 0.35f, "limiter failed (peak %.4f)", limPeak);

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->noise_gate_enabled = 1;
    pShared->noise_gate_threshold = 0.05f;
    FillSine(inBuf, FRAMES, 2, 220.0f, 0.01f);
    process(30);
    CHECK(ComputePeak(outBuf) < 0.001f, "gate failed (peak %.5f)", ComputePeak(outBuf));
    pApo->Reset();

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->delay_enabled = 1;
    pShared->delay_time = 0.05f;
    pShared->delay_feedback = 0.5f;
    FillSine(inBuf, FRAMES, 2, 440.0f, 0.4f);
    process(1);
    inProp.u32BufferFlags = BUFFER_SILENT;
    float echoPeak = 0.0f;
    for (int b = 0; b < 6; ++b) {
        process(1);
        echoPeak = fmaxf(echoPeak, ComputePeak(outBuf));
    }
    CHECK(echoPeak > 0.1f && outProp.u32BufferFlags == BUFFER_VALID, "delay tail through silent buffers failed (%.4f)", echoPeak);
    inProp.u32BufferFlags = BUFFER_VALID;

    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->eq_enabled = 1;
    pShared->gain = 3.0f;
    FillSine(inBuf, FRAMES, 2, 1000.0f, 0.2f);
    process(10);
    float eqPeak = ComputePeak(outBuf);
    CHECK(eqPeak <= 0.71f && eqPeak > 0.05f, "EQ telsiz failed (peak %.4f)", eqPeak);

    // v3 effects through the shared state
    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->pitch_enabled = 1;
    pShared->pitch_semitones = 12.0f;
    {
        std::vector<float> capture;
        for (int b = 0; b < 100; ++b) {
            FillSine(inBuf, FRAMES, 2, 220.0f, 0.3f, 48000.0f, b * FRAMES);
            process(1);
            if (b >= 50) capture.insert(capture.end(), outBuf.begin(), outBuf.end());
        }
        const double e440 = BandEnergy(capture, 0, capture.size() / 2, 2, 440.0, 36.0, 48000.0);
        const double e220 = BandEnergy(capture, 0, capture.size() / 2, 2, 220.0, 36.0, 48000.0);
        CHECK(e440 > e220 * 20.0, "pitch via shared state failed (440: %.4f, 220: %.4f)", e440, e220);
    }

    // Robustness: NaN / Inf / denormals from a broken upstream driver
    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->gain = 2.0f;
    pShared->bass_boost_enabled = 1;
    pShared->bass_boost_db = 12.0f;
    for (size_t i = 0; i < inBuf.size(); ++i) {
        inBuf[i] = (i % 7 == 0) ? NAN : ((i % 11 == 0) ? INFINITY : ((i % 13 == 0) ? 1e-40f : 0.01f));
    }
    process(5);
    bool finite = true;
    for (float v : outBuf) if (!(v == v) || fabsf(v) > 1.0f) finite = false;
    CHECK(finite, "NaN/Inf input leaked to output");

    // Corrupted shared state values must be clamped, never trusted
    InitDefaultNotBasState(pShared);
    pShared->effects_enabled = 1;
    pShared->gain = NAN;
    pShared->distortion = 1e30f;
    pShared->delay_time = -5.0f;
    pShared->pitch_enabled = 1;
    pShared->pitch_semitones = 1e9f;
    pShared->robot_enabled = 1;
    pShared->robot_hz = -1.0f;
    FillSine(inBuf, FRAMES, 2, 300.0f, 0.2f);
    process(10);
    finite = true;
    for (float v : outBuf) if (!(v == v) || fabsf(v) > 1.0f) finite = false;
    CHECK(finite, "corrupted shared state produced invalid audio");

    Section("APOProcess: telemetry");
    CHECK(pShared->apo_heartbeat > 0 && pShared->active_sample_rate == 48000 && pShared->active_channels == 2,
          "telemetry failed (hb %lld, sr %u, ch %u)", pShared->apo_heartbeat, pShared->active_sample_rate, pShared->active_channels);
    CHECK(pShared->engine_version == NOTBAS_ENGINE_VERSION, "engine_version %ld", pShared->engine_version);
    CHECK(pShared->processed_frames > 0, "processed_frames not counted");
    CHECK(pShared->dsp_load >= 0.0f && pShared->dsp_load < 100.0f, "dsp_load %.3f", pShared->dsp_load);
    printf("  heartbeat %lld | %u Hz x %u ch | engine %ld | load %.3f%%\n",
           pShared->apo_heartbeat, pShared->active_sample_rate, pShared->active_channels, pShared->engine_version, pShared->dsp_load);

    Section("COM: RAW mode init, mono + PCM16 negotiation");
    {
        IAudioProcessingObject* pTmp = nullptr;
        if (SUCCEEDED(pGetClass(CLSID_NotBasAPO, IID_PPV_ARGS(&pFactory)))) {
            pFactory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&pTmp));
            pFactory->Release();
        }
        CHECK(pTmp != nullptr, "second instance failed");
        if (pTmp) {
            APOInitSystemEffects3 i3raw{};
            i3raw.APOInit.cbSize = sizeof(i3raw);
            i3raw.APOInit.clsid = CLSID_NotBasAPO;
            i3raw.AudioProcessingMode = AUDIO_SIGNALPROCESSINGMODE_RAW;
            CHECK(SUCCEEDED(pTmp->Initialize(sizeof(i3raw), reinterpret_cast<BYTE*>(&i3raw))), "Initialize RAW failed");
            IAudioMediaType* pMono = MakeFloatType(48000, 1);
            IAudioMediaType* pOutMono = nullptr;
            IAudioMediaType* pOutMono2 = nullptr;
            CHECK(pMono &&
                  SUCCEEDED(pTmp->IsInputFormatSupported(pMono, pMono, &pOutMono)) &&
                  SUCCEEDED(pTmp->IsInputFormatSupported(nullptr, pMono, &pOutMono2)) &&
                  SUCCEEDED(pTmp->IsOutputFormatSupported(nullptr, pMono, &pOutMono2)), "48kHz mono format check failed");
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
            CHECK(SUCCEEDED(CreateAudioMediaType(&pcm16, sizeof(pcm16), &pPcm16)) && pPcm16, "PCM16 media type");
            if (pPcm16 && pMono) {
                HRESULT hrPcm = pTmp->IsInputFormatSupported(pMono, pPcm16, &pSugg);
                CHECK(hrPcm == S_FALSE && pSugg, "PCM16 negotiation hr=0x%08lX", hrPcm);
            }
            if (pSugg) pSugg->Release();
            if (pPcm16) pPcm16->Release();
            if (pMono) pMono->Release();
            pTmp->Release();
        }
    }

    Section("COM: aggregation contract");
    {
        struct DummyOuter final : public IUnknown {
            volatile LONG refCount = 1;
            IUnknown* pInner = nullptr;
            STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
                if (!ppv) return E_POINTER;
                if (IsEqualIID(riid, IID_IUnknown)) { *ppv = static_cast<IUnknown*>(this); AddRef(); return S_OK; }
                return pInner ? pInner->QueryInterface(riid, ppv) : E_NOINTERFACE;
            }
            STDMETHOD_(ULONG, AddRef)() override { return static_cast<ULONG>(InterlockedIncrement(&refCount)); }
            STDMETHOD_(ULONG, Release)() override { return static_cast<ULONG>(InterlockedDecrement(&refCount)); }
        } outer;

        if (SUCCEEDED(pGetClass(CLSID_NotBasAPO, IID_PPV_ARGS(&pFactory)))) {
            IAudioProcessingObject* pBad = nullptr;
            CHECK(pFactory->CreateInstance(&outer, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&pBad)) == CLASS_E_NOAGGREGATION,
                  "aggregation with non-IUnknown accepted");
            if (pBad) pBad->Release();
            HRESULT hrAgg = pFactory->CreateInstance(&outer, IID_IUnknown, reinterpret_cast<void**>(&outer.pInner));
            pFactory->Release();
            CHECK(SUCCEEDED(hrAgg) && outer.pInner, "aggregated CreateInstance(IID_IUnknown) failed");
            if (outer.pInner) {
                IAudioProcessingObject* pAggApo = nullptr;
                IAudioProcessingObjectRT* pAggRt = nullptr;
                IAudioProcessingObjectConfiguration* pAggCfg = nullptr;
                const bool qi = SUCCEEDED(outer.pInner->QueryInterface(IID_PPV_ARGS(&pAggApo))) &&
                                SUCCEEDED(outer.pInner->QueryInterface(IID_PPV_ARGS(&pAggRt))) &&
                                SUCCEEDED(outer.pInner->QueryInterface(IID_PPV_ARGS(&pAggCfg)));
                CHECK(qi && outer.refCount == 4, "aggregated inner QI failed (ref %ld)", outer.refCount);
                if (pAggCfg) pAggCfg->Release();
                if (pAggRt) pAggRt->Release();
                if (pAggApo) pAggApo->Release();
                CHECK(outer.refCount == 1, "outer refCount=%ld expected 1", outer.refCount);
                outer.pInner->Release();
            }
        }
    }

    pCfg->UnlockForProcess();
    pApo->Reset();
    pFmt->Release();
    pSysFx3->Release();
    pCfg->Release();
    pRT->Release();
    pApo->Release();
    FreeLibrary(hDll);
    cleanupState();
    return 0;
}

int main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    printf("notbas v%s test suite\n", NOTBAS_VERSION_STR);

    RunComTests();
    RunDspTests();

    CoUninitialize();
    printf("\n%d checks passed, %d failed\n", g_passes, g_failures);
    if (g_failures == 0) {
        printf("PASS: notbas engine (COM + APOProcess + DSP quality + performance) verified.\n");
        return 0;
    }
    printf("FAIL\n");
    return 1;
}
