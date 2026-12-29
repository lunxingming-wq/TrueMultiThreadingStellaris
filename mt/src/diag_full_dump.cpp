#include "diag_full_dump.h"

#include <cstdio>
#include <cstring>

namespace mts::full_dump {
namespace {

using FnWriteMiniDump = bool (__fastcall*)(const char* path, void* exception, uint32_t tid, bool full);

FnWriteMiniDump o_write = nullptr;
MtLogFn         g_log   = nullptr;

bool __fastcall hk_write(const char* path, void* exception, uint32_t tid, bool full) {
    if (g_log) g_log("FULLDUMP writing full memory dump tid=%u (game asked for full=%d)", tid, full ? 1 : 0);
    const bool ok = o_write(path, exception, tid, true);
    if (g_log) g_log("FULLDUMP done ok=%d", ok ? 1 : 0);
    return ok;
}

} // namespace

OptModuleResult init_diag_full_dump(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "diag_full_dump";
    if (!mts_env_bool(L"MTS_DIAG_FULL_DUMP", false)) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_DIAG_FULL_DUMP=0)");
        return res;
    }
    res.enabled = true;
    const uintptr_t target = ctx.exe_base + kWriteMiniDump;
    if (!ctx.exe_base || std::memcmp(reinterpret_cast<const void*>(target), kWriteMiniDumpSig, sizeof(kWriteMiniDumpSig)) != 0) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: dump writer signature mismatch");
        return res;
    }
    g_log = ctx.log_fn;
    res.installed = mts_install_detour("full_dump_writer", target, reinterpret_cast<void*>(&hk_write),
                                       reinterpret_cast<void**>(&o_write), kWriteMiniDumpSig, sizeof(kWriteMiniDumpSig));
    res.hooks_ok     = res.installed ? 1u : 0u;
    res.hooks_failed = res.installed ? 0u : 1u;
    std::snprintf(res.summary, sizeof(res.summary), "%s (a crash writes about 6 GB)", res.installed ? "ARMED" : "failed");
    return res;
}

void shutdown_diag_full_dump(bool process_terminating) {
    (void)process_terminating; // Detours are removed centrally by mts_uninstall_all_detours().
}

} // namespace mts::full_dump
