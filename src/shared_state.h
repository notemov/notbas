#pragma once
#include <windows.h>
#include <stdint.h>

// {7E4A9D12-5B3C-48A1-9F20-6C8D3E1A4B88}
static const GUID CLSID_NotBasAPO = {
    0x7e4a9d12, 0x5b3c, 0x48a1, { 0x9f, 0x20, 0x6c, 0x8d, 0x3e, 0x1a, 0x4b, 0x88 }
};

// Previous NotMod CLSID (auto-cleaned on migrate/install)
// {7E4A9D12-5B3C-48A1-9F20-6C8D3E1A4B77}
static const wchar_t* OLD_NOTMOD_CLSID_STR = L"{7E4A9D12-5B3C-48A1-9F20-6C8D3E1A4B77}";

static const wchar_t* NOTBAS_APO_CLSID_STR = L"{7E4A9D12-5B3C-48A1-9F20-6C8D3E1A4B88}";
static const wchar_t* NOTBAS_PROGRAM_DIR   = L"C:\\Program Files\\NotBas";
static const wchar_t* NOTBAS_APO_DEST_DLL  = L"C:\\Program Files\\NotBas\\notbas_apo.dll";
static const wchar_t* NOTBAS_DATA_DIR      = L"C:\\ProgramData\\NotBas";
static const wchar_t* NOTBAS_STATE_FILE    = L"C:\\ProgramData\\NotBas\\state.bin";
static const wchar_t* OLD_NOTMOD_DATA_DIR  = L"C:\\ProgramData\\NotMod";

static const uint32_t NOTBAS_STATE_MAGIC   = 0x4E424153; // 'NBAS'
static const uint32_t NOTBAS_STATE_VERSION = 2;

#pragma pack(push, 8)
struct NotBasSharedState {
    uint32_t magic;
    uint32_t version;

    // Control fields (written by GUI, read by engine in audiodg.exe)
    volatile LONG  effects_enabled;
    volatile float gain;                  // 0.0 .. 50.0 (applied as gain^2)
    volatile float distortion;            // 1.0 .. 100.0
    volatile float clipping;              // 0.01 .. 1.0
    volatile LONG  limiter_enabled;
    volatile float limiter_threshold;     // 0.1 .. 1.0
    volatile LONG  noise_gate_enabled;
    volatile float noise_gate_threshold;  // 0.001 .. 0.05
    volatile LONG  delay_enabled;
    volatile float delay_time;            // 0.05 .. 1.0 seconds
    volatile float delay_feedback;        // 0.0 .. 0.9
    volatile LONG  eq_enabled;            // Telsiz effect
    volatile LONG  bass_boost_enabled;    // Low-shelf bass boost
    volatile float bass_boost_db;         // 0.0 .. 30.0 dB

    // Telemetry fields (written by engine, read by GUI)
    volatile LONGLONG apo_heartbeat;
    volatile ULONGLONG last_tick_ms;
    volatile float current_volume_peak;
    volatile float output_volume_peak;
    volatile UINT32 active_sample_rate;
    volatile UINT32 active_channels;
    volatile LONG  apo_instances;
    volatile LONG  last_init_hr;
};
#pragma pack(pop)

inline void InitDefaultNotBasState(NotBasSharedState* s) {
    if (!s) return;
    s->magic = NOTBAS_STATE_MAGIC;
    s->version = NOTBAS_STATE_VERSION;
    s->effects_enabled = 0;
    s->gain = 1.0f;
    s->distortion = 1.0f;
    s->clipping = 1.0f;
    s->limiter_enabled = 0;
    s->limiter_threshold = 0.8f;
    s->noise_gate_enabled = 0;
    s->noise_gate_threshold = 0.005f;
    s->delay_enabled = 0;
    s->delay_time = 0.3f;
    s->delay_feedback = 0.5f;
    s->eq_enabled = 0;
    s->bass_boost_enabled = 0;
    s->bass_boost_db = 0.0f;
    s->apo_heartbeat = 0;
    s->last_tick_ms = 0;
    s->current_volume_peak = 0.0f;
    s->output_volume_peak = 0.0f;
    s->active_sample_rate = 0;
    s->active_channels = 0;
    s->apo_instances = 0;
    s->last_init_hr = 0;
}
