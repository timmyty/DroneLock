// vise-shim.h: small wrapper around VISE's script and native calls (native plugin, ABI 1.8+).
// Natives are only called from the VISE script fiber.
#pragma once
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cstring>
#include <atomic>
#include "vise.h"

namespace viseshim {
inline const vise_host_api_v1* host = nullptr;
inline vise_handle_t scriptHandle{};
inline vise_native_ctx_v1 call{};
inline uint64_t callHash = 0;
inline void (*scriptBody)() = nullptr;
inline std::atomic<bool> hostReady{false};

inline vise_str_view_t view(const char* s) { return vise_str_view_t{s, strlen(s)}; }

inline void VISE_CALL fiberEntry(void*) { if (scriptBody) scriptBody(); }

inline void wait(DWORD ms) { if (host && host->script_wait) host->script_wait(host->ctx, (double)ms); }
inline void nativeInit(uint64_t hash) { call = {}; call.size = sizeof call; callHash = hash; }
inline void nativePush(uint64_t v) { if (call.arg_count < VISE_NATIVE_MAX_ARGS) call.args[call.arg_count++] = v; }
inline uint64_t* nativeCall() {
    if (!host || !host->invoke_native) return nullptr;
    if (host->invoke_native(host->ctx, callHash, &call) != VISE_OK) return nullptr;
    return call.returns;
}
// True once natives can be called. Registers the script fiber on first success.
inline bool startScript(void (*body)()) {
    if (!host || !hostReady.load()) return false;
    int32_t present = 0;
    if (!host->query_capability || host->query_capability(host->ctx, view("natives"), &present) != VISE_OK || !present) return false;
    present = 0;
    if (host->query_capability(host->ctx, view("fibers"), &present) != VISE_OK || !present || !host->register_script) return false;
    scriptBody = body;
    return host->register_script(host->ctx, fiberEntry, nullptr, &scriptHandle) == VISE_OK;
}
inline void log(const char* s) { if (host && host->log) host->log(host->ctx, VISE_LOG_INFO, view(s)); }

// Finds an export in any loaded module (the other Shower Anywhere plugin may be loaded
// from plugins\ under any file name, including VISE's hot-reload copies).
inline FARPROC findExport(const char* name) {
    HMODULE mods[1024]; DWORD need = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &need)) return nullptr;
    for (DWORD i = 0; i < need / sizeof(HMODULE) && i < 1024; ++i)
        if (FARPROC f = GetProcAddress(mods[i], name)) return f;
    return nullptr;
}
} // namespace viseshim
