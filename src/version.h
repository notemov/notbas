#pragma once

// Single source of truth for the notbas version (used by C++ code and .rc files).
#define NOTBAS_VER_MAJOR 3
#define NOTBAS_VER_MINOR 0
#define NOTBAS_VER_PATCH 0

#define NOTBAS_VERSION_STR   "3.0.0"
#define NOTBAS_VERSION_WSTR  L"3.0.0"
#define NOTBAS_VERSION_RC    3,0,0,0
#define NOTBAS_VERSION_RCSTR "3.0.0.0"

// Engine version as an integer (major*10000 + minor*100 + patch), reported by the APO via telemetry.
#define NOTBAS_ENGINE_VERSION (NOTBAS_VER_MAJOR * 10000 + NOTBAS_VER_MINOR * 100 + NOTBAS_VER_PATCH)
