#pragma once

// Magpie.Bridge: the C ABI boundary between the Rust + Slint front-end host
// (rust-ui) and the C++ core. Exported functions must stay leaf-simple:
// UTF-8 strings in, UTF-8 strings out, no C++ objects across the boundary.
//
// Lifetime rules:
//  - Strings returned to the caller are owned by the bridge and remain valid
//    until the next call to magpie_bridge_free_string.
//  - All functions are thread-safe; magpie_bridge_initialize must be called
//    once before anything else and returns the bridge ABI version it speaks.

#include <stdint.h>

#if defined(MAGPIE_BRIDGE_EXPORTS)
#define BRIDGE_API __declspec(dllexport)
#else
#define BRIDGE_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#else
#include <stdbool.h>
#endif

// Returns the ABI version of the bridge, or 0 when the DLL cannot speak the
// contract the host expects (reserved for future breaking changes).
BRIDGE_API int32_t magpie_bridge_abi_version(void);

// One-time initialization: logging, config directory discovery. Returns true
// on success. Safe to call again; later calls are no-ops returning the first
// result.
BRIDGE_API bool magpie_bridge_initialize(void);

// Frees a string previously returned by this bridge.
BRIDGE_API void magpie_bridge_free_string(const char* s);

// ---------------------------------------------------------------------------
// Configuration file access (config.json, portable-mode aware).
// ---------------------------------------------------------------------------

// Full path of the active config.json, UTF-8. The host displays it in
// Settings > 配置文件位置. Never null after successful initialization.
BRIDGE_API const char* magpie_bridge_config_path(void);

// Reads the active config.json verbatim (UTF-8, BOM tolerated on input but
// never emitted). Returns null when the file does not exist yet.
BRIDGE_API const char* magpie_bridge_read_config(void);

// Validates JSON text. Returns true when the document parses as an object.
// The bridge intentionally accepts the same grammar as the legacy reader:
// UTF-8, no comments, root must be an object.
BRIDGE_API bool magpie_bridge_validate_config(const char* json);

// Atomically replaces the active config.json. Returns false on I/O failure;
// GetLastError-style detail is written to the log, not returned.
// The write is crash-safe: content lands in config.json.tmp first, then a
// rename replaces the old file, mirroring ConfigPersistence.
BRIDGE_API bool magpie_bridge_write_config(const char* json);

// Returns a curated status snapshot as JSON:
// { "abiVersion", "configPath", "configExists", "configBytes",
//   "configValid", "portableMode", "logPath", "effectsInstalled" }
BRIDGE_API const char* magpie_bridge_status_json(void);

// ---------------------------------------------------------------------------
// Effect catalog / picker modules (slim distribution).
//
// Slim exposes two user-facing effect modules: frame generation (补帧) and
// general-purpose upscaling (通用). Antialiasing (抗锯齿) and sharpening
// (锐化细节) stay available as purpose interfaces for effects and hosts.
// ---------------------------------------------------------------------------

// Returns the localized effect catalog snapshot as JSON. `language` accepts
// "zh-Hans" or "en-US"; null/unknown falls back to the system UI language
// (Chinese -> zh-Hans, otherwise en-US). Snapshot shape:
// {
//   "abiVersion": 1, "language": "zh-Hans",
//   "effectsDirectory": "<exe dir>/effects", "installedCount": N,
//   "categories": [{ "id", "name", "description", "interface", "installedCount", "subcategories": [] }],
//   "modules": [{ "id": "frame"|"upscale", "name", "description",
//                 "effects": [{ "id", "name", "summary", "details", "level",
//                               "recommendation", "purposes": [], "installed", "nvidiaRtx" }] }],
//   "interfaces": [{ "id": "antialiasing"|"sharpen", "name", "description",
//                    "purposes": [], "subcategories": [] }]
// }
// The catalog text is embedded in the DLL; the installed flag comes from a
// fresh scan of `<exe dir>/effects/**/*.hlsl` on every call. Returns null
// before initialization or when the embedded catalog resource is missing.
BRIDGE_API const char* magpie_bridge_effects_json(const char* language);

#ifdef __cplusplus
}
#endif
