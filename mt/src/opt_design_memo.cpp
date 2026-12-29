#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "opt_design_memo.h"
#include "config.h"

#include <intrin.h>

#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <new>
#include <windows.h>

namespace mts::design_memo {

namespace {

// ============================================================================
// Audited 12-Byte Prologue Signatures (Stellaris v4.6.2 9281, TS=0x6b12a621)
// All 4 sites are exact .pdata BeginAddress entries with non-branching,
// RIP-relative-free stolen bytes:
//   - DM1 0x007e37e0: 5B `48 89 5c 24 10`       (mov [rsp+10h], rbx)
//   - DM2 0x007e4a90: 7B `48 8b c4 44 89 48 20` (mov rax, rsp; mov [rax+20h], r9d)
//   - DM3 0x007246d0: 5B `48 89 5c 24 08`       (mov [rsp+8], rbx)
//   - DM4 0x005e3860: 5B `48 89 5c 24 08`       (mov [rsp+8], rbx)
// ============================================================================

constexpr uint8_t kSigDesignAt[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89
};
constexpr uint8_t kSigDesignAux[12] = {
    0x48, 0x8b, 0xc4, 0x44, 0x89, 0x48, 0x20, 0x44, 0x88, 0x40, 0x18, 0x48
};
constexpr uint8_t kSigWeightAt[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89
};
constexpr uint8_t kSigGateAt[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48
};

constexpr DesignMemoVerifyEntry kVerifyTable[] = {
    { "DM1_DesignAt",  rva::kDesignAt,  kSigDesignAt,  sizeof(kSigDesignAt),  false },
    { "DM2_DesignAux", rva::kDesignAux, kSigDesignAux, sizeof(kSigDesignAux), false },
    { "DM3_WeightAt",  rva::kWeightAt,  kSigWeightAt,  sizeof(kSigWeightAt),  false },
    { "DM4_GateAt",    rva::kGateAt,    kSigGateAt,    sizeof(kSigGateAt),    false },
};

// ============================================================================
// Engine Function Pointer Typedefs (Windows x64 __fastcall)
// ============================================================================

using FnDesignAt  = uint64_t (__fastcall*)(void* country, void* section, void* unused_r8, void* slot_ctx, uint32_t role_flag);
using FnDesignAux = uint64_t (__fastcall*)(void* country, void* section, uint8_t mode_r8b, uint32_t role_flag, void* slot_ctx);
using FnWeightAt  = int64_t* (__fastcall*)(uintptr_t comp, int64_t* out_w, uintptr_t scope);
using FnGateAt    = uint8_t  (__fastcall*)(uintptr_t comp, uintptr_t design, uintptr_t country, uintptr_t slot_obj, uint32_t slot_type, uint8_t is_hidden);

// ============================================================================
// Per-Thread Lazy Memo Tables & Lock-Free Telemetry
// ============================================================================

constexpr size_t   kTebTlsSlotsOffset = 0x1480u;
constexpr uint32_t kMaxThreads        = 256u;
constexpr size_t   kWeightTableMask   = rva::kWeightTableCap - 1u;
constexpr size_t   kGateTableMask     = rva::kGateTableCap - 1u;
constexpr uint32_t kMaxVerifyLogs     = 8u;

static_assert((rva::kWeightTableCap & (rva::kWeightTableCap - 1u)) == 0u, "kWeightTableCap must be power of 2");
static_assert((rva::kGateTableCap & (rva::kGateTableCap - 1u)) == 0u, "kGateTableCap must be power of 2");

struct WeightEntry {
    uintptr_t comp      = 0;
    uintptr_t mods_ptr  = 0;
    int64_t   base_val  = 0;
    int64_t   weight    = 0;
    int32_t   mod_count = 0;
    uint32_t  gen       = 0;
};

struct GateEntry {
    uintptr_t comp          = 0;
    uintptr_t design        = 0;
    uintptr_t country       = 0;
    uintptr_t slot_obj      = 0;
    uint64_t  design_digest = 0;
    uint32_t  slot_type     = 0;
    uint32_t  gen           = 0;
    uint8_t   is_hidden     = 0;
    uint8_t   result        = 0;
    uint8_t   pad[6]        = {};
};

enum class ScopeKind : uint8_t {
    DesignAt  = 0,
    DesignAux = 1,
};

struct ScopeFrame {
    ScopeKind kind            = ScopeKind::DesignAt;
    bool      has_scope       = false;
    bool      weight_disabled = false;
    bool      gate_disabled   = false;
    uintptr_t scope_ptr       = 0;
    uint8_t   scope_bytes[rva::kScopeSnapshotBytes]{};
    uint32_t  weight_gen      = 0;
    uint32_t  gate_gen        = 0;
    WeightEntry* weights      = nullptr; // Lazily allocated array[kWeightTableCap]
    GateEntry*   gates        = nullptr; // Lazily allocated array[kGateTableCap] only when GATE=1
};

#pragma warning(push)
#pragma warning(disable: 4324)
struct alignas(64) ThreadState {
    uint32_t   scope_depth = 0;
    bool       in_verify   = false;
    ScopeFrame scopes[rva::kMaxScopeDepth]{};

    // Outer scopes
    uint64_t design_at_calls        = 0;
    uint64_t design_aux_calls       = 0;
    uint64_t depth_overflows        = 0;

    // weightAt counters
    uint64_t weight_calls           = 0;
    uint64_t weight_hits            = 0;
    uint64_t weight_misses          = 0;
    uint64_t weight_fallbacks       = 0;
    uint64_t weight_debug_bypass    = 0;
    uint64_t weight_scope_changes   = 0;
    uint64_t weight_scope_mutated   = 0;
    uint64_t weight_table_full      = 0;
    uint64_t weight_wrong_ret       = 0;
    uint64_t design_at_weight_hits  = 0;
    uint64_t design_aux_weight_hits = 0;

    // gateAt counters
    uint64_t gate_calls             = 0;
    uint64_t gate_hits              = 0;
    uint64_t gate_misses            = 0;
    uint64_t gate_fallbacks         = 0;
    uint64_t gate_table_full        = 0;
};
#pragma warning(pop)

struct GlobalState {
    bool      enabled      = false;
    bool      installed    = false;
    bool      aux_enabled  = false;
    bool      gate_enabled = false;
    bool      fast_teb_tls = false;
    bool      mock_active  = false;
    uint32_t  hooks_ok     = 0;
    uint32_t  hooks_failed = 0;
    uintptr_t exe_base     = 0;
    MtLogFn   log_fn       = nullptr;

    FnDesignAt  orig_design_at  = nullptr;
    FnDesignAux orig_design_aux = nullptr;
    FnWeightAt  orig_weight_at  = nullptr;
    FnGateAt    orig_gate_at    = nullptr;

    const uint32_t* p_global_rng = nullptr;
    const uint8_t*  p_debug_byte = nullptr;

    uintptr_t mock_ret_weight = 0;
    uintptr_t mock_ret_gate   = 0;
    bool      skip_ret_check  = false;

    uint64_t verify_limit = 0;
    std::atomic<uint64_t> weight_verify_checks{0};
    std::atomic<uint64_t> weight_verify_mismatches{0};
    std::atomic<uint64_t> weight_verify_rng_diffs{0};
    std::atomic<uint64_t> weight_verify_scope_diff{0};
    std::atomic<uint64_t> weight_verify_ret_diffs{0};
    std::atomic<uint64_t> gate_verify_checks{0};
    std::atomic<uint64_t> gate_verify_mismatches{0};
    std::atomic<uint64_t> gate_verify_rng_diffs{0};
    std::atomic<uint32_t> verify_logs_emitted{0};

    DWORD tls_idx = TLS_OUT_OF_INDEXES;
    volatile LONG thread_count = 0;
    std::atomic<ThreadState*> threads[kMaxThreads]{};
    ThreadState* test_fallback_tls = nullptr;
};

GlobalState g_dm{};

void dm_logf(const char* fmt, ...) noexcept {
    if (!g_dm.log_fn || !fmt) {
        return;
    }
    char buf[1024]{};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    g_dm.log_fn("%s", buf);
}

inline uint32_t read_global_rng_count() noexcept {
    return g_dm.p_global_rng ? *g_dm.p_global_rng : 0u;
}

inline bool is_debug_mode_on() noexcept {
    return g_dm.p_debug_byte && (*g_dm.p_debug_byte != 0u);
}

inline uint32_t hash_weight_key(uintptr_t comp) noexcept {
    const uint64_t v = static_cast<uint64_t>(comp >> 4);
    uint64_t h = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
    return static_cast<uint32_t>(h ^ (h >> 31));
}

inline uint32_t hash_gate_key(
    uintptr_t comp,
    uintptr_t design,
    uintptr_t country,
    uintptr_t slot_obj,
    uint32_t  slot_type,
    uint8_t   is_hidden,
    uint64_t  design_digest) noexcept
{
    uint64_t h = static_cast<uint64_t>(comp) ^ (static_cast<uint64_t>(design) * 0x9e3779b97f4a7c15ULL);
    h ^= (static_cast<uint64_t>(country) * 0xbf58476d1ce4e5b9ULL);
    h ^= (static_cast<uint64_t>(slot_obj) * 0x94d049bb133111ebULL);
    h ^= (design_digest ^ (static_cast<uint64_t>(slot_type) << 8) ^ is_hidden);
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
    return static_cast<uint32_t>(h ^ (h >> 31));
}

inline uint64_t fnv1a_mix_u64(uint64_t h, uint64_t val) noexcept {
    h ^= val;
    h *= 0x100000001b3ULL;
    return h;
}

inline bool probe_fast_teb_tls(DWORD tls_idx) noexcept {
    if (tls_idx == TLS_OUT_OF_INDEXES || tls_idx >= 64u) {
        return false;
    }
    void* const saved = TlsGetValue(tls_idx);
    void* const sentinel = reinterpret_cast<void*>(static_cast<uintptr_t>(0x5A3C96E1u));
    if (!TlsSetValue(tls_idx, sentinel)) {
        return false;
    }
    const uintptr_t teb = __readgsqword(0x30u);
    void* const read_back = *reinterpret_cast<void* const*>(
        teb + kTebTlsSlotsOffset + static_cast<size_t>(tls_idx) * sizeof(void*));
    TlsSetValue(tls_idx, saved);
    return read_back == sentinel;
}

inline ThreadState* get_thread_state_fast() noexcept {
    if (g_dm.mock_active && g_dm.tls_idx == TLS_OUT_OF_INDEXES) {
        return g_dm.test_fallback_tls;
    }
    if (g_dm.tls_idx == TLS_OUT_OF_INDEXES) {
        return nullptr;
    }
    if (g_dm.fast_teb_tls) {
        const uintptr_t teb = __readgsqword(0x30u);
        return *reinterpret_cast<ThreadState* const*>(
            teb + kTebTlsSlotsOffset + static_cast<size_t>(g_dm.tls_idx) * sizeof(void*));
    }
    return static_cast<ThreadState*>(TlsGetValue(g_dm.tls_idx));
}

ThreadState* get_or_alloc_thread_state() noexcept {
    ThreadState* ts = get_thread_state_fast();
    if (ts != nullptr) {
        return ts;
    }
    void* const raw = VirtualAlloc(nullptr, sizeof(ThreadState), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (raw == nullptr) {
        return nullptr;
    }
    ts = new (raw) ThreadState{};

    if (g_dm.tls_idx != TLS_OUT_OF_INDEXES) {
        if (!TlsSetValue(g_dm.tls_idx, ts)) {
            ts->~ThreadState();
            VirtualFree(ts, 0u, MEM_RELEASE);
            return nullptr;
        }
    } else if (g_dm.mock_active) {
        g_dm.test_fallback_tls = ts;
    }

    const LONG idx = InterlockedIncrement(&g_dm.thread_count) - 1;
    if (idx >= 0 && static_cast<uint32_t>(idx) < kMaxThreads) {
        g_dm.threads[idx].store(ts, std::memory_order_release);
    }
    return ts;
}

bool ensure_weight_table(ScopeFrame& frame) noexcept {
    if (frame.weights != nullptr) {
        return true;
    }
    const size_t bytes = rva::kWeightTableCap * sizeof(WeightEntry);
    void* const raw = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (raw == nullptr) {
        return false;
    }
    frame.weights = static_cast<WeightEntry*>(raw);
    // ScopeGuard assigned a non-zero generation. Zero denotes an empty cell.
    return true;
}

bool ensure_gate_table(ScopeFrame& frame) noexcept {
    if (frame.gates != nullptr) {
        return true;
    }
    const size_t bytes = rva::kGateTableCap * sizeof(GateEntry);
    void* const raw = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (raw == nullptr) {
        return false;
    }
    frame.gates = static_cast<GateEntry*>(raw);
    // Retain the generation assigned on entry, including the very first call.
    return true;
}

inline void bump_weight_gen(ScopeFrame& frame) noexcept {
    if (++frame.weight_gen == 0u) {
        if (frame.weights != nullptr) {
            std::memset(frame.weights, 0, rva::kWeightTableCap * sizeof(WeightEntry));
        }
        frame.weight_gen = 1u;
    }
}

inline void bump_gate_gen(ScopeFrame& frame) noexcept {
    if (++frame.gate_gen == 0u) {
        if (frame.gates != nullptr) {
            std::memset(frame.gates, 0, rva::kGateTableCap * sizeof(GateEntry));
        }
        frame.gate_gen = 1u;
    }
}

void release_thread_state(ThreadState* ts) noexcept {
    if (ts == nullptr) {
        return;
    }
    for (uint32_t i = 0; i < rva::kMaxScopeDepth; ++i) {
        if (ts->scopes[i].weights != nullptr) {
            VirtualFree(ts->scopes[i].weights, 0u, MEM_RELEASE);
            ts->scopes[i].weights = nullptr;
        }
        if (ts->scopes[i].gates != nullptr) {
            VirtualFree(ts->scopes[i].gates, 0u, MEM_RELEASE);
            ts->scopes[i].gates = nullptr;
        }
    }
    ts->~ThreadState();
    VirtualFree(ts, 0u, MEM_RELEASE);
}

inline bool claim_verify_slot(std::atomic<uint64_t>& counter) noexcept {
    const uint64_t limit = g_dm.verify_limit;
    if (limit == 0u) {
        return false;
    }
    if (limit == UINT64_MAX) {
        counter.fetch_add(1u, std::memory_order_relaxed);
        return true;
    }
    uint64_t cur = counter.load(std::memory_order_relaxed);
    while (cur < limit) {
        if (counter.compare_exchange_weak(cur, cur + 1u, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

inline bool match_ret_weight(uintptr_t ret_addr) noexcept {
    if (g_dm.mock_active) {
        if (g_dm.skip_ret_check) {
            return true;
        }
        if (g_dm.mock_ret_weight != 0u) {
            return ret_addr == g_dm.mock_ret_weight;
        }
    }
    return g_dm.exe_base != 0u && ret_addr == (g_dm.exe_base + rva::kRetWeightFromE5d3c0);
}

inline bool match_ret_gate(uintptr_t ret_addr) noexcept {
    if (g_dm.mock_active) {
        if (g_dm.skip_ret_check) {
            return true;
        }
        if (g_dm.mock_ret_gate != 0u) {
            return ret_addr == g_dm.mock_ret_gate;
        }
    }
    return g_dm.exe_base != 0u && ret_addr == (g_dm.exe_base + rva::kRetGateFromE5d3c0);
}

// Private offline correlation with MEDG. No game objects, IDs or payloads.
// Buffer on the calling thread and emit only once at shutdown.
struct ScopeSample {
    LARGE_INTEGER begin{}, end{};
    uint64_t calls{}, hits{};
    DWORD tid{};
    bool aux{};
};
constexpr unsigned kMaxScopeSamples = 4096;
ScopeSample samples[kMaxScopeSamples]{};
std::atomic<unsigned> sample_count{0};
struct ScopeGuard {
    ThreadState* ts     = nullptr;
    bool         pushed = false;
    ScopeSample sample{};

    ScopeGuard(ScopeKind kind) noexcept {
        ts = get_or_alloc_thread_state();
        if (ts == nullptr) {
            return;
        }
        if (kind == ScopeKind::DesignAt) {
            ++ts->design_at_calls;
        } else {
            ++ts->design_aux_calls;
        }
        if (ts->scope_depth >= rva::kMaxScopeDepth) {
            ++ts->depth_overflows;
            // The untracked scope must never consume entries from its parent.
            ts->scopes[ts->scope_depth - 1u].weight_disabled = true;
            ts->scopes[ts->scope_depth - 1u].gate_disabled = true;
            return;
        }
        ScopeFrame& f = ts->scopes[ts->scope_depth++];
        f.kind            = kind;
        f.has_scope       = false;
        f.weight_disabled = false;
        f.gate_disabled   = false;
        f.scope_ptr       = 0u;
        bump_weight_gen(f);
        if (g_dm.gate_enabled) {
            bump_gate_gen(f);
        }
        pushed = true;
        if (!g_dm.mock_active && ts->scope_depth == 1) {
            sample.aux = kind == ScopeKind::DesignAux;
            sample.calls = ts->weight_calls;
            sample.hits = ts->weight_hits;
            sample.tid = GetCurrentThreadId();
            QueryPerformanceCounter(&sample.begin);
        }
    }

    ~ScopeGuard() noexcept {
        if (pushed && ts != nullptr && ts->scope_depth > 0u) {
            if (sample.tid) {
                QueryPerformanceCounter(&sample.end);
                sample.calls = ts->weight_calls - sample.calls;
                sample.hits = ts->weight_hits - sample.hits;
                const unsigned index = sample_count.fetch_add(1u, std::memory_order_relaxed);
                if (index < kMaxScopeSamples) samples[index] = sample;
            }
            --ts->scope_depth;
            if (ts->scope_depth) {
                auto& parent = ts->scopes[ts->scope_depth - 1u];
                bump_weight_gen(parent);
                bump_gate_gen(parent);
            }
        }
    }
};

void bind_default_exe_pointers(uintptr_t exe_base) noexcept {
    g_dm.p_global_rng = reinterpret_cast<const uint32_t*>(exe_base + rva::kGblGlobalRngCount);
    g_dm.p_debug_byte = reinterpret_cast<const uint8_t*>(exe_base + rva::kGblGameRulesDebugByte);
}

} // namespace

// ============================================================================
// Pure Testable Helpers
// ============================================================================

uint64_t parse_design_memo_verify_limit(const wchar_t* value) noexcept {
    if (value == nullptr || value[0] == L'\0') {
        return 0u;
    }
    while (*value == L' ' || *value == L'\t') {
        ++value;
    }
    if (*value == L'\0') {
        return 0u;
    }
    if (_wcsicmp(value, L"all") == 0) {
        return UINT64_MAX;
    }
    wchar_t* end = nullptr;
    const unsigned long long n = std::wcstoull(value, &end, 10);
    if (end == value) {
        return 0u;
    }
    return static_cast<uint64_t>(n);
}

bool compute_design_slot_digest(uintptr_t design, uint64_t* out_digest) noexcept {
    if (design == 0u || out_digest == nullptr) {
        return false;
    }
    const int32_t sec_count = *reinterpret_cast<const int32_t*>(design + rva::kDesignSectionsCntOff);
    const int32_t extra_count = *reinterpret_cast<const int32_t*>(design + rva::kDesignExtraCntOff);
    if (sec_count < 0 || sec_count > rva::kMaxDigestSections ||
        extra_count < 0 || extra_count > rva::kMaxDigestExtra)
    {
        return false;
    }

    uint64_t h = 0xcbf29ce484222325ULL;
    h = fnv1a_mix_u64(h, static_cast<uint64_t>(sec_count));
    h = fnv1a_mix_u64(h, static_cast<uint64_t>(extra_count));

    if (sec_count > 0) {
        const uintptr_t* const sections = *reinterpret_cast<const uintptr_t* const*>(
            design + rva::kDesignSectionsPtrOff);
        if (sections == nullptr) {
            return false;
        }
        int32_t total_slots = 0;
        for (int32_t s = 0; s < sec_count; ++s) {
            const uintptr_t sec = sections[s];
            h = fnv1a_mix_u64(h, static_cast<uint64_t>(sec));
            if (sec == 0u) {
                return false;
            }
            const int32_t slot_count = *reinterpret_cast<const int32_t*>(sec + rva::kSectionSlotsCntOff);
            if (slot_count < 0) {
                return false;
            }
            total_slots += slot_count;
            if (total_slots > rva::kMaxDigestTotalSlots) {
                return false;
            }
            h = fnv1a_mix_u64(h, static_cast<uint64_t>(slot_count));
            if (slot_count > 0) {
                const uint8_t* const slots = *reinterpret_cast<const uint8_t* const*>(
                    sec + rva::kSectionSlotsPtrOff);
                if (slots == nullptr) {
                    return false;
                }
                for (int32_t j = 0; j < slot_count; ++j) {
                    const uint8_t* const slot = slots + static_cast<size_t>(j) * rva::kSlotStrideBytes;
                    const uintptr_t slot_id = *reinterpret_cast<const uintptr_t*>(slot + rva::kSlotIdOff);
                    const uintptr_t comp = *reinterpret_cast<const uintptr_t*>(slot + rva::kSlotCompOff);
                    h = fnv1a_mix_u64(h, static_cast<uint64_t>(slot_id));
                    h = fnv1a_mix_u64(h, static_cast<uint64_t>(comp));
                }
            }
        }
    }

    if (extra_count > 0) {
        const uintptr_t* const extras = *reinterpret_cast<const uintptr_t* const*>(
            design + rva::kDesignExtraPtrOff);
        if (extras == nullptr) {
            return false;
        }
        for (int32_t e = 0; e < extra_count; ++e) {
            h = fnv1a_mix_u64(h, static_cast<uint64_t>(extras[e]));
        }
    }

    *out_digest = h;
    return true;
}

// ============================================================================
// Detours DM1 / DM2: Outer Scope Boundaries (0x007e37e0 / 0x007e4a90)
// ============================================================================

uint64_t __fastcall hk_design_at(void* country, void* section, void* unused_r8, void* slot_ctx, uint32_t role_flag) {
    ScopeGuard guard(ScopeKind::DesignAt);
    return g_dm.orig_design_at(country, section, unused_r8, slot_ctx, role_flag);
}

uint64_t __fastcall hk_design_aux(void* country, void* section, uint8_t mode_r8b, uint32_t role_flag, void* slot_ctx) {
    ScopeGuard guard(ScopeKind::DesignAux);
    return g_dm.orig_design_aux(country, section, mode_r8b, role_flag, slot_ctx);
}

// ============================================================================
// Detour DM3: 0x007246d0 - weightAt(comp, out_w, scope) -> out_w
// ============================================================================

int64_t* __fastcall hk_weight_at(uintptr_t comp, int64_t* out_w, uintptr_t scope) {
    ThreadState* const ts = get_thread_state_fast();
    if (ts == nullptr || ts->scope_depth == 0u || ts->in_verify) {
        return g_dm.orig_weight_at(comp, out_w, scope);
    }

    const uintptr_t ret_addr = reinterpret_cast<uintptr_t>(_ReturnAddress());
    if (!match_ret_weight(ret_addr)) {
        return g_dm.orig_weight_at(comp, out_w, scope);
    }

    ++ts->weight_calls;
    ScopeFrame& frame = ts->scopes[ts->scope_depth - 1u];

    if (frame.weight_disabled || comp == 0u || out_w == nullptr || scope == 0u) {
        ++ts->weight_fallbacks;
        return g_dm.orig_weight_at(comp, out_w, scope);
    }
    if (is_debug_mode_on()) {
        ++ts->weight_debug_bypass;
        return g_dm.orig_weight_at(comp, out_w, scope);
    }

    const uint8_t* const scope_ptr_bytes = reinterpret_cast<const uint8_t*>(scope);
    if (!frame.has_scope) {
        frame.has_scope = true;
        frame.scope_ptr = scope;
        std::memcpy(frame.scope_bytes, scope_ptr_bytes, rva::kScopeSnapshotBytes);
    } else if (scope != frame.scope_ptr ||
               std::memcmp(frame.scope_bytes, scope_ptr_bytes, rva::kScopeSnapshotBytes) != 0)
    {
        ++ts->weight_scope_changes;
        frame.scope_ptr = scope;
        std::memcpy(frame.scope_bytes, scope_ptr_bytes, rva::kScopeSnapshotBytes);
        bump_weight_gen(frame);
    }

    if (!ensure_weight_table(frame)) {
        ++ts->weight_fallbacks;
        return g_dm.orig_weight_at(comp, out_w, scope);
    }

    const uintptr_t mods_ptr  = *reinterpret_cast<const uintptr_t*>(comp + rva::kCompModsPtrOff);
    const int64_t   base_val  = *reinterpret_cast<const int64_t*>(comp + rva::kCompBaseWeightOff);
    const int32_t   mod_count = *reinterpret_cast<const int32_t*>(comp + rva::kCompModCountOff);

    const uint32_t h0 = hash_weight_key(comp);
    WeightEntry* slot = nullptr;
    for (uint32_t step = 0u; step < rva::kMaxProbeSteps; ++step) {
        WeightEntry& cand = frame.weights[(h0 + step) & kWeightTableMask];
        if (cand.gen != frame.weight_gen) {
            slot = &cand;
            break;
        }
        if (cand.comp == comp &&
            cand.mods_ptr == mods_ptr &&
            cand.base_val == base_val &&
            cand.mod_count == mod_count)
        {
            slot = &cand;
            break;
        }
    }

    if (slot == nullptr) {
        ++ts->weight_table_full;
        return g_dm.orig_weight_at(comp, out_w, scope);
    }

    if (slot->gen == frame.weight_gen) {
        ++ts->weight_hits;
        if (frame.kind == ScopeKind::DesignAt) {
            ++ts->design_at_weight_hits;
        } else {
            ++ts->design_aux_weight_hits;
        }
        const int64_t cached_w = slot->weight;

        if (claim_verify_slot(g_dm.weight_verify_checks)) {
            const uint32_t rng_before = read_global_rng_count();
            ts->in_verify = true;
            int64_t* const check_ret = g_dm.orig_weight_at(comp, out_w, scope);
            ts->in_verify = false;
            const uint32_t rng_after = read_global_rng_count();
            const bool ret_ok   = (check_ret == out_w);
            const int64_t verify_val = ret_ok ? *out_w : 0;
            const bool val_ok   = (verify_val == cached_w);
            const bool rng_ok   = (rng_after == rng_before);
            const bool scope_ok = (std::memcmp(frame.scope_bytes, scope_ptr_bytes, rva::kScopeSnapshotBytes) == 0);

            if (!ret_ok || !val_ok || !rng_ok || !scope_ok) {
                g_dm.weight_verify_mismatches.fetch_add(1u, std::memory_order_relaxed);
                if (!ret_ok) {
                    g_dm.weight_verify_ret_diffs.fetch_add(1u, std::memory_order_relaxed);
                }
                if (!rng_ok) {
                    g_dm.weight_verify_rng_diffs.fetch_add(1u, std::memory_order_relaxed);
                }
                if (!scope_ok) {
                    g_dm.weight_verify_scope_diff.fetch_add(1u, std::memory_order_relaxed);
                }
                const uint32_t logged = g_dm.verify_logs_emitted.fetch_add(1u, std::memory_order_relaxed);
                if (logged < kMaxVerifyLogs) {
                    dm_logf("[opt_design_memo] VERIFY MISMATCH weight comp=0x%llx cached=%lld orig=%lld ret_ok=%d rng_ok=%d scope_ok=%d rng=%u->%u\n",
                            static_cast<unsigned long long>(comp),
                            static_cast<long long>(cached_w),
                            static_cast<long long>(verify_val),
                            ret_ok ? 1 : 0,
                            rng_ok ? 1 : 0,
                            scope_ok ? 1 : 0,
                            rng_before,
                            rng_after);
                }
                frame.weight_disabled = true;
                return check_ret;
            }
            // Full verification is observation-only even when the values match.
            return check_ret;
        }

        *out_w = cached_w;
        return out_w;
    }

    ++ts->weight_misses;
    const uint32_t rng_before = read_global_rng_count();
    const auto generation = frame.weight_gen;
    int64_t* const ret = g_dm.orig_weight_at(comp, out_w, scope);
    if (rng_before != read_global_rng_count() || generation != frame.weight_gen) {
        frame.weight_disabled = true;
        ++ts->weight_scope_mutated;
        return ret;
    }
    if (ret != out_w) {
        ++ts->weight_wrong_ret;
        frame.weight_disabled = true;
        return ret;
    }
    if (std::memcmp(frame.scope_bytes, scope_ptr_bytes, rva::kScopeSnapshotBytes) != 0) {
        ++ts->weight_scope_mutated;
        frame.weight_disabled = true;
        return ret;
    }

    slot->comp      = comp;
    slot->mods_ptr  = mods_ptr;
    slot->base_val  = base_val;
    slot->weight    = *out_w;
    slot->mod_count = mod_count;
    slot->gen       = frame.weight_gen;
    return ret;
}

// ============================================================================
// Detour DM4: 0x005e3860 - gateAt(comp, design, country, slot_obj, slot_type, is_hidden)
// ============================================================================

uint8_t __fastcall hk_gate_at(
    uintptr_t comp,
    uintptr_t design,
    uintptr_t country,
    uintptr_t slot_obj,
    uint32_t  slot_type,
    uint8_t   is_hidden)
{
    ThreadState* const ts = get_thread_state_fast();
    if (ts == nullptr || ts->scope_depth == 0u || ts->in_verify || !g_dm.gate_enabled) {
        return g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    }

    const uintptr_t ret_addr = reinterpret_cast<uintptr_t>(_ReturnAddress());
    if (!match_ret_gate(ret_addr)) {
        return g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    }

    ++ts->gate_calls;
    ScopeFrame& frame = ts->scopes[ts->scope_depth - 1u];

    if (frame.gate_disabled || comp == 0u || design == 0u || country == 0u || slot_obj == 0u) {
        ++ts->gate_fallbacks;
        return g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    }

    // Bypass unaudited 0x00e90c50 branch in 0x00723a90 (line 383: [comp+0x7f0]->[+0x110]->byte[+0x178] != 0)
    const uintptr_t type_info = *reinterpret_cast<const uintptr_t*>(comp + rva::kCompTypeInfoOff);
    if (type_info == 0u) {
        ++ts->gate_fallbacks;
        return g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    }
    const uintptr_t type_sub = *reinterpret_cast<const uintptr_t*>(type_info + rva::kTypeInfoSubOff);
    if (type_sub == 0u || *reinterpret_cast<const uint8_t*>(type_sub + rva::kTypeSubSpecialFlagOff) != 0u) {
        ++ts->gate_fallbacks;
        return g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    }

    uint64_t design_digest = 0u;
    if (!compute_design_slot_digest(design, &design_digest) || !ensure_gate_table(frame)) {
        ++ts->gate_fallbacks;
        return g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    }

    const uint32_t h0 = hash_gate_key(comp, design, country, slot_obj, slot_type, is_hidden, design_digest);
    GateEntry* slot = nullptr;
    for (uint32_t step = 0u; step < rva::kMaxProbeSteps; ++step) {
        GateEntry& cand = frame.gates[(h0 + step) & kGateTableMask];
        if (cand.gen != frame.gate_gen) {
            slot = &cand;
            break;
        }
        if (cand.comp == comp &&
            cand.design == design &&
            cand.country == country &&
            cand.slot_obj == slot_obj &&
            cand.design_digest == design_digest &&
            cand.slot_type == slot_type &&
            cand.is_hidden == is_hidden)
        {
            slot = &cand;
            break;
        }
    }

    if (slot == nullptr) {
        ++ts->gate_table_full;
        return g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    }

    if (slot->gen == frame.gate_gen) {
        ++ts->gate_hits;
        const uint8_t cached_res = slot->result;

        if (claim_verify_slot(g_dm.gate_verify_checks)) {
            const uint32_t rng_before = read_global_rng_count();
            ts->in_verify = true;
            const uint8_t orig_res = g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
            ts->in_verify = false;
            const uint32_t rng_after = read_global_rng_count();
            const bool val_ok = (orig_res == cached_res);
            const bool rng_ok = (rng_after == rng_before);
            if (!val_ok || !rng_ok) {
                g_dm.gate_verify_mismatches.fetch_add(1u, std::memory_order_relaxed);
                if (!rng_ok) {
                    g_dm.gate_verify_rng_diffs.fetch_add(1u, std::memory_order_relaxed);
                }
                const uint32_t logged = g_dm.verify_logs_emitted.fetch_add(1u, std::memory_order_relaxed);
                if (logged < kMaxVerifyLogs) {
                    dm_logf("[opt_design_memo] VERIFY MISMATCH gate comp=0x%llx design=0x%llx slot=0x%llx type=%u cached=%u orig=%u rng_ok=%d\n",
                            static_cast<unsigned long long>(comp),
                            static_cast<unsigned long long>(design),
                            static_cast<unsigned long long>(slot_obj),
                            slot_type,
                            static_cast<unsigned>(cached_res),
                            static_cast<unsigned>(orig_res),
                            rng_ok ? 1 : 0);
                }
                frame.gate_disabled = true;
                return orig_res;
            }
        }
        return cached_res;
    }

    ++ts->gate_misses;
    const uint8_t res = g_dm.orig_gate_at(comp, design, country, slot_obj, slot_type, is_hidden);
    slot->comp          = comp;
    slot->design        = design;
    slot->country       = country;
    slot->slot_obj      = slot_obj;
    slot->design_digest = design_digest;
    slot->slot_type     = slot_type;
    slot->gen           = frame.gate_gen;
    slot->is_hidden     = is_hidden;
    slot->result        = res;
    return res;
}

// ============================================================================
// Test Controls & Introspection
// ============================================================================

void configure_design_memo_test_mock_env(const DesignMemoTestMockEnv* env) noexcept {
    if (env == nullptr) {
        g_dm.mock_active     = false;
        g_dm.orig_design_at  = nullptr;
        g_dm.orig_design_aux = nullptr;
        g_dm.orig_weight_at  = nullptr;
        g_dm.orig_gate_at    = nullptr;
        g_dm.p_global_rng    = nullptr;
        g_dm.p_debug_byte    = nullptr;
        g_dm.mock_ret_weight = 0u;
        g_dm.mock_ret_gate   = 0u;
        g_dm.skip_ret_check  = false;
        g_dm.aux_enabled     = false;
        g_dm.gate_enabled    = false;
        g_dm.verify_limit    = 0u;
        g_dm.enabled         = false;
        g_dm.installed       = false;
        return;
    }

    g_dm.mock_active     = true;
    g_dm.enabled         = true;
    g_dm.installed       = true;
    g_dm.orig_design_at  = reinterpret_cast<FnDesignAt>(env->orig_design_at);
    g_dm.orig_design_aux = reinterpret_cast<FnDesignAux>(env->orig_design_aux);
    g_dm.orig_weight_at  = reinterpret_cast<FnWeightAt>(env->orig_weight_at);
    g_dm.orig_gate_at    = reinterpret_cast<FnGateAt>(env->orig_gate_at);
    g_dm.p_global_rng    = env->p_global_rng;
    g_dm.p_debug_byte    = env->p_debug_byte;
    g_dm.mock_ret_weight = env->mock_ret_weight;
    g_dm.mock_ret_gate   = env->mock_ret_gate;
    g_dm.skip_ret_check  = env->skip_ret_check;
    g_dm.aux_enabled     = env->aux_enabled;
    g_dm.gate_enabled    = env->gate_enabled;
    g_dm.verify_limit    = env->verify_limit;
    if (g_dm.tls_idx == TLS_OUT_OF_INDEXES) {
        g_dm.tls_idx      = TlsAlloc();
        g_dm.fast_teb_tls = probe_fast_teb_tls(g_dm.tls_idx);
    }
}

void reset_design_memo_stats() noexcept {
    const LONG n = g_dm.thread_count;
    const uint32_t bound = (n <= 0)
        ? 0u
        : (static_cast<uint32_t>(n) < kMaxThreads ? static_cast<uint32_t>(n) : kMaxThreads);
    for (uint32_t i = 0; i < bound; ++i) {
        ThreadState* const ts = g_dm.threads[i].load(std::memory_order_acquire);
        if (ts == nullptr) {
            continue;
        }
        ts->design_at_calls        = 0u;
        ts->design_aux_calls       = 0u;
        ts->depth_overflows        = 0u;
        ts->weight_calls           = 0u;
        ts->weight_hits            = 0u;
        ts->weight_misses          = 0u;
        ts->weight_fallbacks       = 0u;
        ts->weight_debug_bypass    = 0u;
        ts->weight_scope_changes   = 0u;
        ts->weight_scope_mutated   = 0u;
        ts->weight_table_full      = 0u;
        ts->weight_wrong_ret       = 0u;
        ts->design_at_weight_hits  = 0u;
        ts->design_aux_weight_hits = 0u;
        ts->gate_calls             = 0u;
        ts->gate_hits              = 0u;
        ts->gate_misses            = 0u;
        ts->gate_fallbacks         = 0u;
        ts->gate_table_full        = 0u;
    }
    g_dm.weight_verify_checks.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_mismatches.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_rng_diffs.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_scope_diff.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_ret_diffs.store(0u, std::memory_order_relaxed);
    g_dm.gate_verify_checks.store(0u, std::memory_order_relaxed);
    g_dm.gate_verify_mismatches.store(0u, std::memory_order_relaxed);
    g_dm.gate_verify_rng_diffs.store(0u, std::memory_order_relaxed);
    g_dm.verify_logs_emitted.store(0u, std::memory_order_relaxed);
}

size_t get_design_memo_verify_table(const DesignMemoVerifyEntry** out_entries) noexcept {
    if (out_entries != nullptr) {
        *out_entries = kVerifyTable;
    }
    return sizeof(kVerifyTable) / sizeof(kVerifyTable[0]);
}

DesignMemoStatsSnapshot get_design_memo_stats() noexcept {
    DesignMemoStatsSnapshot s{};
    s.enabled      = g_dm.enabled;
    s.installed    = g_dm.installed;
    s.aux_enabled  = g_dm.aux_enabled;
    s.gate_enabled = g_dm.gate_enabled;
    s.fast_teb_tls = g_dm.fast_teb_tls;
    s.hooks_ok     = g_dm.hooks_ok;
    s.hooks_failed = g_dm.hooks_failed;
    s.verify_limit = g_dm.verify_limit;

    const LONG n = g_dm.thread_count;
    const uint32_t bound = (n <= 0)
        ? 0u
        : (static_cast<uint32_t>(n) < kMaxThreads ? static_cast<uint32_t>(n) : kMaxThreads);
    for (uint32_t i = 0; i < bound; ++i) {
        const ThreadState* const ts = g_dm.threads[i].load(std::memory_order_acquire);
        if (ts == nullptr) {
            continue;
        }
        s.design_at_calls        += ts->design_at_calls;
        s.design_aux_calls       += ts->design_aux_calls;
        s.depth_overflows        += ts->depth_overflows;
        s.weight_calls           += ts->weight_calls;
        s.weight_hits            += ts->weight_hits;
        s.weight_misses          += ts->weight_misses;
        s.weight_fallbacks       += ts->weight_fallbacks;
        s.weight_debug_bypass    += ts->weight_debug_bypass;
        s.weight_scope_changes   += ts->weight_scope_changes;
        s.weight_scope_mutated   += ts->weight_scope_mutated;
        s.weight_table_full      += ts->weight_table_full;
        s.weight_wrong_ret       += ts->weight_wrong_ret;
        s.design_at_weight_hits  += ts->design_at_weight_hits;
        s.design_aux_weight_hits += ts->design_aux_weight_hits;
        s.gate_calls             += ts->gate_calls;
        s.gate_hits              += ts->gate_hits;
        s.gate_misses            += ts->gate_misses;
        s.gate_fallbacks         += ts->gate_fallbacks;
        s.gate_table_full        += ts->gate_table_full;
    }

    s.weight_verify_checks     = g_dm.weight_verify_checks.load(std::memory_order_relaxed);
    s.weight_verify_mismatches = g_dm.weight_verify_mismatches.load(std::memory_order_relaxed);
    s.weight_verify_rng_diffs  = g_dm.weight_verify_rng_diffs.load(std::memory_order_relaxed);
    s.weight_verify_scope_diff = g_dm.weight_verify_scope_diff.load(std::memory_order_relaxed);
    s.weight_verify_ret_diffs  = g_dm.weight_verify_ret_diffs.load(std::memory_order_relaxed);
    s.gate_verify_checks       = g_dm.gate_verify_checks.load(std::memory_order_relaxed);
    s.gate_verify_mismatches   = g_dm.gate_verify_mismatches.load(std::memory_order_relaxed);
    s.gate_verify_rng_diffs    = g_dm.gate_verify_rng_diffs.load(std::memory_order_relaxed);
    return s;
}

size_t format_design_memo_shutdown_summary(char* buf, size_t buf_cap, const DesignMemoStatsSnapshot& s) noexcept {
    if (buf == nullptr || buf_cap == 0u) {
        return 0u;
    }
    const int n = std::snprintf(
        buf,
        buf_cap,
        "[opt_design_memo] shutdown: dat=%llu daux=%llu ovf=%llu "
        "w_calls=%llu w_hits=%llu(at=%llu,aux=%llu) w_miss=%llu w_fb=%llu "
        "w_dbg=%llu w_schg=%llu w_smut=%llu w_full=%llu w_wret=%llu "
        "g_on=%d g_calls=%llu g_hits=%llu g_miss=%llu g_fb=%llu g_full=%llu "
        "v_w=%llu/%llu(rng=%llu,sc=%llu,ret=%llu) v_g=%llu/%llu(rng=%llu)\n",
        static_cast<unsigned long long>(s.design_at_calls),
        static_cast<unsigned long long>(s.design_aux_calls),
        static_cast<unsigned long long>(s.depth_overflows),
        static_cast<unsigned long long>(s.weight_calls),
        static_cast<unsigned long long>(s.weight_hits),
        static_cast<unsigned long long>(s.design_at_weight_hits),
        static_cast<unsigned long long>(s.design_aux_weight_hits),
        static_cast<unsigned long long>(s.weight_misses),
        static_cast<unsigned long long>(s.weight_fallbacks),
        static_cast<unsigned long long>(s.weight_debug_bypass),
        static_cast<unsigned long long>(s.weight_scope_changes),
        static_cast<unsigned long long>(s.weight_scope_mutated),
        static_cast<unsigned long long>(s.weight_table_full),
        static_cast<unsigned long long>(s.weight_wrong_ret),
        s.gate_enabled ? 1 : 0,
        static_cast<unsigned long long>(s.gate_calls),
        static_cast<unsigned long long>(s.gate_hits),
        static_cast<unsigned long long>(s.gate_misses),
        static_cast<unsigned long long>(s.gate_fallbacks),
        static_cast<unsigned long long>(s.gate_table_full),
        static_cast<unsigned long long>(s.weight_verify_checks),
        static_cast<unsigned long long>(s.weight_verify_mismatches),
        static_cast<unsigned long long>(s.weight_verify_rng_diffs),
        static_cast<unsigned long long>(s.weight_verify_scope_diff),
        static_cast<unsigned long long>(s.weight_verify_ret_diffs),
        static_cast<unsigned long long>(s.gate_verify_checks),
        static_cast<unsigned long long>(s.gate_verify_mismatches),
        static_cast<unsigned long long>(s.gate_verify_rng_diffs));
    if (n <= 0) {
        buf[0] = '\0';
        return 0u;
    }
    return static_cast<size_t>(n) < buf_cap ? static_cast<size_t>(n) : (buf_cap - 1u);
}

// ============================================================================
// Module Lifecycle
// ============================================================================

OptModuleResult init_opt_design_memo(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "design_memo";

    g_dm.enabled      = false;
    g_dm.installed    = false;
    g_dm.aux_enabled  = false;
    g_dm.gate_enabled = false;
    g_dm.mock_active  = false;
    g_dm.hooks_ok     = 0u;
    g_dm.hooks_failed = 0u;
    g_dm.exe_base     = ctx.exe_base;
    g_dm.log_fn       = ctx.log_fn;
    g_dm.weight_verify_checks.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_mismatches.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_rng_diffs.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_scope_diff.store(0u, std::memory_order_relaxed);
    g_dm.weight_verify_ret_diffs.store(0u, std::memory_order_relaxed);
    g_dm.gate_verify_checks.store(0u, std::memory_order_relaxed);
    g_dm.gate_verify_mismatches.store(0u, std::memory_order_relaxed);
    g_dm.gate_verify_rng_diffs.store(0u, std::memory_order_relaxed);
    g_dm.verify_logs_emitted.store(0u, std::memory_order_relaxed);

    const bool want_memo = mts_env_bool(kEnvDesignMemo, false);
    if (!want_memo) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_DESIGN_MEMO=0)");
        return res;
    }

    g_dm.aux_enabled  = mts_env_bool(kEnvDesignMemoAux, true);
    g_dm.gate_enabled = mts_env_bool(kEnvDesignMemoGate, false);

    wchar_t verify_buf[64]{};
    const DWORD vlen = GetEnvironmentVariableW(kEnvDesignMemoVerify, verify_buf, 64u);
    g_dm.verify_limit = (vlen > 0u && vlen < 64u) ? parse_design_memo_verify_limit(verify_buf) : 0u;

    g_dm.enabled = true;
    res.enabled  = true;

    if (ctx.exe_base == 0u) {
        res.hooks_failed  = 1u;
        g_dm.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "failed: exe_base == 0");
        return res;
    }

    if (g_dm.tls_idx == TLS_OUT_OF_INDEXES) {
        g_dm.tls_idx      = TlsAlloc();
        g_dm.fast_teb_tls = probe_fast_teb_tls(g_dm.tls_idx);
    }
    if (g_dm.tls_idx == TLS_OUT_OF_INDEXES) {
        res.hooks_failed  = 1u;
        g_dm.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "failed: TlsAlloc failed");
        return res;
    }

    bind_default_exe_pointers(ctx.exe_base);

    auto install_hook = [&](const char* name, uint32_t rva, void* detour, void** out_orig,
                            const uint8_t* sig, size_t sig_len) {
        if (mts_install_detour(name, ctx.exe_base + rva, detour, out_orig, sig, sig_len)) {
            ++res.hooks_ok;
        } else {
            ++res.hooks_failed;
        }
    };

    install_hook(
        "DM1_DesignAt",
        rva::kDesignAt,
        reinterpret_cast<void*>(&hk_design_at),
        reinterpret_cast<void**>(&g_dm.orig_design_at),
        kSigDesignAt,
        sizeof(kSigDesignAt));

    if (g_dm.aux_enabled) {
        install_hook(
            "DM2_DesignAux",
            rva::kDesignAux,
            reinterpret_cast<void*>(&hk_design_aux),
            reinterpret_cast<void**>(&g_dm.orig_design_aux),
            kSigDesignAux,
            sizeof(kSigDesignAux));
    }

    install_hook(
        "DM3_WeightAt",
        rva::kWeightAt,
        reinterpret_cast<void*>(&hk_weight_at),
        reinterpret_cast<void**>(&g_dm.orig_weight_at),
        kSigWeightAt,
        sizeof(kSigWeightAt));

    if (g_dm.gate_enabled) {
        install_hook(
            "DM4_GateAt",
            rva::kGateAt,
            reinterpret_cast<void*>(&hk_gate_at),
            reinterpret_cast<void**>(&g_dm.orig_gate_at),
            kSigGateAt,
            sizeof(kSigGateAt));
    }

    res.installed     = (res.hooks_ok > 0u && res.hooks_failed == 0u);
    g_dm.installed    = res.installed;
    g_dm.hooks_ok     = res.hooks_ok;
    g_dm.hooks_failed = res.hooks_failed;

    std::snprintf(
        res.summary,
        sizeof(res.summary),
        "hooks=%u/%u aux=%d gate=%d teb_tls=%d verify=%s",
        res.hooks_ok,
        res.hooks_ok + res.hooks_failed,
        g_dm.aux_enabled ? 1 : 0,
        g_dm.gate_enabled ? 1 : 0,
        g_dm.fast_teb_tls ? 1 : 0,
        g_dm.verify_limit > 0u ? "on" : "off");

    dm_logf("[opt_design_memo] %s\n", res.summary);
    return res;
}

void shutdown_opt_design_memo(bool process_terminating) {
    if (!g_dm.enabled && g_dm.tls_idx == TLS_OUT_OF_INDEXES && g_dm.test_fallback_tls == nullptr) {
        return;
    }

    if (g_dm.enabled && g_dm.log_fn != nullptr) {
        const DesignMemoStatsSnapshot snap = get_design_memo_stats();
        const unsigned n = sample_count.load(std::memory_order_relaxed);
        for (unsigned i=0; i<n && i<kMaxScopeSamples; ++i) {
            const auto& x = samples[i];
            dm_logf("[weight-scope] %lld %lld %lu %d %llu %llu", x.begin.QuadPart,
                x.end.QuadPart, x.tid, int(x.aux), x.calls, x.hits);
        }
        dm_logf("[weight-total] %u", n);
        char summary[768]{};
        if (format_design_memo_shutdown_summary(summary, sizeof(summary), snap) > 0u) {
            dm_logf("%s", summary);
        }
    }

    if (!process_terminating) {
        const LONG n = InterlockedExchange(&g_dm.thread_count, 0);
        const uint32_t bound = (n <= 0)
            ? 0u
            : (static_cast<uint32_t>(n) < kMaxThreads ? static_cast<uint32_t>(n) : kMaxThreads);
        for (uint32_t i = 0; i < bound; ++i) {
            ThreadState* const ts = g_dm.threads[i].exchange(nullptr, std::memory_order_acq_rel);
            release_thread_state(ts);
        }
        if (g_dm.test_fallback_tls != nullptr) {
            release_thread_state(g_dm.test_fallback_tls);
            g_dm.test_fallback_tls = nullptr;
        }
        if (g_dm.tls_idx != TLS_OUT_OF_INDEXES) {
            TlsFree(g_dm.tls_idx);
            g_dm.tls_idx      = TLS_OUT_OF_INDEXES;
            g_dm.fast_teb_tls = false;
        }
    }

    g_dm.enabled      = false;
    g_dm.installed    = false;
    g_dm.aux_enabled  = false;
    g_dm.gate_enabled = false;
}

void append_opt_design_memo_json(char* buf, size_t buf_cap, size_t* pos) {
    const DesignMemoStatsSnapshot s = get_design_memo_stats();
    if (!s.enabled) {
        mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": false}");
        return;
    }

    mts_json_appendf(
        buf,
        buf_cap,
        pos,
        "{"
        "\"enabled\": true, "
        "\"installed\": %s, "
        "\"aux_enabled\": %s, "
        "\"gate_enabled\": %s, "
        "\"fast_teb_tls\": %s, "
        "\"hooks_ok\": %u, "
        "\"hooks_failed\": %u, "
        "\"design_at_calls\": %llu, "
        "\"design_aux_calls\": %llu, "
        "\"depth_overflows\": %llu, "
        "\"weight_calls\": %llu, "
        "\"weight_hits\": %llu, "
        "\"weight_misses\": %llu, "
        "\"weight_fallbacks\": %llu, "
        "\"weight_debug_bypass\": %llu, "
        "\"weight_scope_changes\": %llu, "
        "\"weight_scope_mutated\": %llu, "
        "\"weight_table_full\": %llu, "
        "\"weight_wrong_ret\": %llu, "
        "\"design_at_weight_hits\": %llu, "
        "\"design_aux_weight_hits\": %llu, "
        "\"gate_calls\": %llu, "
        "\"gate_hits\": %llu, "
        "\"gate_misses\": %llu, "
        "\"gate_fallbacks\": %llu, "
        "\"gate_table_full\": %llu, "
        "\"verify_enabled\": %s, "
        "\"weight_verify_checks\": %llu, "
        "\"weight_verify_mismatches\": %llu, "
        "\"weight_verify_rng_diffs\": %llu, "
        "\"weight_verify_scope_diff\": %llu, "
        "\"weight_verify_ret_diffs\": %llu, "
        "\"gate_verify_checks\": %llu, "
        "\"gate_verify_mismatches\": %llu, "
        "\"gate_verify_rng_diffs\": %llu"
        "}",
        s.installed ? "true" : "false",
        s.aux_enabled ? "true" : "false",
        s.gate_enabled ? "true" : "false",
        s.fast_teb_tls ? "true" : "false",
        s.hooks_ok,
        s.hooks_failed,
        static_cast<unsigned long long>(s.design_at_calls),
        static_cast<unsigned long long>(s.design_aux_calls),
        static_cast<unsigned long long>(s.depth_overflows),
        static_cast<unsigned long long>(s.weight_calls),
        static_cast<unsigned long long>(s.weight_hits),
        static_cast<unsigned long long>(s.weight_misses),
        static_cast<unsigned long long>(s.weight_fallbacks),
        static_cast<unsigned long long>(s.weight_debug_bypass),
        static_cast<unsigned long long>(s.weight_scope_changes),
        static_cast<unsigned long long>(s.weight_scope_mutated),
        static_cast<unsigned long long>(s.weight_table_full),
        static_cast<unsigned long long>(s.weight_wrong_ret),
        static_cast<unsigned long long>(s.design_at_weight_hits),
        static_cast<unsigned long long>(s.design_aux_weight_hits),
        static_cast<unsigned long long>(s.gate_calls),
        static_cast<unsigned long long>(s.gate_hits),
        static_cast<unsigned long long>(s.gate_misses),
        static_cast<unsigned long long>(s.gate_fallbacks),
        static_cast<unsigned long long>(s.gate_table_full),
        s.verify_limit > 0u ? "true" : "false",
        static_cast<unsigned long long>(s.weight_verify_checks),
        static_cast<unsigned long long>(s.weight_verify_mismatches),
        static_cast<unsigned long long>(s.weight_verify_rng_diffs),
        static_cast<unsigned long long>(s.weight_verify_scope_diff),
        static_cast<unsigned long long>(s.weight_verify_ret_diffs),
        static_cast<unsigned long long>(s.gate_verify_checks),
        static_cast<unsigned long long>(s.gate_verify_mismatches),
        static_cast<unsigned long long>(s.gate_verify_rng_diffs));
}

} // namespace mts::design_memo
