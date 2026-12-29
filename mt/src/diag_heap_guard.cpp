#include "diag_heap_guard.h"
#include "heap_quarantine.h"
#include "opt_allocator.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace mts::heap_guard {
namespace {

constexpr size_t   kPage        = 4096u;
constexpr size_t   kMaxBlocks   = 1u << 22;
constexpr size_t   kMetaChunk   = 4096u;      // Block records committed at a time
constexpr uint32_t kMaxReports  = 48u;
constexpr size_t   kHeapMaxReq  = static_cast<size_t>(-0x20);

struct Block {
    uintptr_t         first_page;             // Block pages, followed by one guard page
    uintptr_t         user;
    size_t            pages;
    size_t            size;
    std::atomic<uint32_t> live;
    uint32_t          free_tid;
    void*             alloc_stack[kMaxFrames];
    void*             free_stack[kMaxFrames];
};

struct State {
    uintptr_t  base      = 0;
    uintptr_t  end       = 0;
    uintptr_t  next      = 0;                 // Guarded by lock
    size_t     min_block = 0;
    size_t     min_realloc = 0;               // Lower limit for realloc, which grows the entity pool tables
    Block*     blocks    = nullptr;
    size_t     meta_committed = 0;            // Guarded by lock
    std::atomic<size_t> count{0};
    SRWLOCK    lock      = SRWLOCK_INIT;
    PVOID      veh       = nullptr;
    MtLogFn    log_fn    = nullptr;
    uintptr_t  exe_base  = 0;
    uintptr_t  self_base = 0;
};

State g;
std::atomic<uint64_t> g_allocs{0}, g_frees{0}, g_reallocs{0}, g_exhausted{0}, g_live_bytes{0};
std::atomic<uint32_t> g_faults{0}, g_write_faults{0};
SRWLOCK     g_report_lock = SRWLOCK_INIT;
FaultReport g_last{};
bool        g_has_last = false;

// Blocks are appended in address order, so a binary search finds the owner.
Block* find_block(uintptr_t a) noexcept {
    size_t lo = 0, hi = g.count.load(std::memory_order_acquire);
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2u;
        if (g.blocks[mid].first_page <= a) lo = mid + 1u; else hi = mid;
    }
    return lo ? &g.blocks[lo - 1u] : nullptr;
}

void format_addr(char* out, size_t cap, uintptr_t a) noexcept {
    if (g.exe_base && a >= g.exe_base && a < g.exe_base + 0x03a68000u) {
        std::snprintf(out, cap, "exe+%llx", static_cast<unsigned long long>(a - g.exe_base));
    } else if (g.self_base && a >= g.self_base && a < g.self_base + 0x01000000u) {
        std::snprintf(out, cap, "mt+%llx", static_cast<unsigned long long>(a - g.self_base));
    } else {
        std::snprintf(out, cap, "%llx", static_cast<unsigned long long>(a));
    }
}

void log_stack(const char* label, void* const* frames, size_t n) noexcept {
    char line[512];
    int  pos = std::snprintf(line, sizeof(line), "HEAPGUARD   %s", label);
    for (size_t i = 0; i < n && frames[i] && pos > 0 && pos < 470; ++i) {
        char one[40];
        format_addr(one, sizeof(one), reinterpret_cast<uintptr_t>(frames[i]));
        pos += std::snprintf(line + pos, sizeof(line) - static_cast<size_t>(pos), " %s", one);
    }
    g.log_fn("%s", line);
}

size_t unwind(const CONTEXT& start, void** out, size_t cap) noexcept {
    CONTEXT ctx = start;
    size_t  n   = 0;
    while (n < cap && ctx.Rip) {
        out[n++] = reinterpret_cast<void*>(ctx.Rip);
        DWORD64 image = 0;
        auto* fn = RtlLookupFunctionEntry(ctx.Rip, &image, nullptr);
        if (!fn) {                            // Leaf or generated thunk: return address is on top
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<void*>(ctx.Rsp), &mbi, sizeof(mbi)) ||
                mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) break;
            ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
            ctx.Rsp += 8;
            continue;
        }
        void*   handler = nullptr;
        DWORD64 frame   = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx.Rip, fn, &ctx, &handler, &frame, nullptr);
    }
    return n;
}

const char* kind_name(FaultKind k) noexcept {
    switch (k) {
        case FaultKind::use_after_free: return "use_after_free";
        case FaultKind::underrun:       return "underrun";
        case FaultKind::double_free:    return "double_free";
        default:                        return "overrun";
    }
}

void report(FaultKind kind, bool is_write, uintptr_t addr, const Block* b, const CONTEXT* ctx) noexcept {
    const uint32_t seq = g_faults.fetch_add(1u, std::memory_order_relaxed);
    if (is_write) g_write_faults.fetch_add(1u, std::memory_order_relaxed);
    AcquireSRWLockExclusive(&g_report_lock);
    g_last            = {};
    g_last.kind       = kind;
    g_last.is_write   = is_write;
    g_last.tid        = GetCurrentThreadId();
    g_last.address    = addr;
    g_last.block      = b ? b->user : 0;
    g_last.block_size = b ? b->size : 0;
    g_last.rip        = ctx ? static_cast<uintptr_t>(ctx->Rip) : 0;
    g_has_last        = true;
    if (seq < kMaxReports && g.log_fn) {
        char at[40] = "-";
        if (ctx) format_addr(at, sizeof(at), g_last.rip);
        g.log_fn("HEAPGUARD #%u %s %s at=%s tid=%u addr=%llx block=%llx size=%llu offset=%lld blocks=%llu",
                 seq + 1u, kind_name(kind), is_write ? "WRITE" : "read", at, g_last.tid,
                 static_cast<unsigned long long>(addr), static_cast<unsigned long long>(g_last.block),
                 static_cast<unsigned long long>(g_last.block_size),
                 static_cast<long long>(addr - g_last.block),
                 static_cast<unsigned long long>(g.count.load(std::memory_order_relaxed)));
        if (ctx) {
            g.log_fn("HEAPGUARD   regs rax=%llx rcx=%llx rdx=%llx rbx=%llx rsi=%llx rdi=%llx r8=%llx r9=%llx "
                     "r10=%llx r11=%llx r12=%llx r13=%llx r14=%llx r15=%llx",
                     ctx->Rax, ctx->Rcx, ctx->Rdx, ctx->Rbx, ctx->Rsi, ctx->Rdi, ctx->R8, ctx->R9,
                     ctx->R10, ctx->R11, ctx->R12, ctx->R13, ctx->R14, ctx->R15);
            void* frames[24] = {};
            log_stack("now  ", frames, unwind(*ctx, frames, 24));
        }
        if (b) {
            log_stack("alloc", b->alloc_stack, kMaxFrames);
            if (!b->live.load(std::memory_order_acquire)) {
                g.log_fn("HEAPGUARD   freed by tid=%u", b->free_tid);
                log_stack("free ", b->free_stack, kMaxFrames);
            }
        }
    }
    ReleaseSRWLockExclusive(&g_report_lock);
}

LONG CALLBACK on_exception(EXCEPTION_POINTERS* ep) noexcept {
    const EXCEPTION_RECORD& er = *ep->ExceptionRecord;
    if (er.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er.NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t addr = static_cast<uintptr_t>(er.ExceptionInformation[1]);
    if (addr < g.base || addr >= g.end || er.ExceptionInformation[0] > 1u) {
        // A register holding the quarantine pattern means a freed block was read and trusted.
        const DWORD64* const regs = &ep->ContextRecord->Rax;
        for (int i = 0; heap_quarantine::active() && i < 16; ++i) {
            if ((regs[i] >> 16) != (heap_quarantine::kPattern >> 16)) continue;
            report(FaultKind::use_after_free, er.ExceptionInformation[0] == 1u, addr, nullptr, ep->ContextRecord);
            break;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const bool   is_write = er.ExceptionInformation[0] == 1u;
    Block* const b        = find_block(addr);
    if (!b) return EXCEPTION_CONTINUE_SEARCH;

    // Another thread may have opened this page while we were on the way here.
    void* const page = reinterpret_cast<void*>(addr & ~(kPage - 1u));
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(page, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT &&
        (mbi.Protect == PAGE_READWRITE || (!is_write && mbi.Protect == PAGE_READONLY))) {
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    const bool freed = b->live.load(std::memory_order_acquire) == 0u && addr < b->first_page + b->pages * kPage;
    report(freed ? FaultKind::use_after_free : FaultKind::overrun, is_write, addr, b, ep->ContextRecord);

    // Reads open the page read-only so a later write to it is still caught.
    if (!VirtualAlloc(page, kPage, MEM_COMMIT, is_write ? PAGE_READWRITE : PAGE_READONLY)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

} // namespace

bool arena_init(size_t va_bytes, size_t min_block, MtLogFn log_fn, uintptr_t exe_base) noexcept {
    if (g.base || va_bytes < 16u * kPage) return false;
    void* const va   = VirtualAlloc(nullptr, va_bytes, MEM_RESERVE, PAGE_NOACCESS);
    void* const meta = VirtualAlloc(nullptr, kMaxBlocks * sizeof(Block), MEM_RESERVE, PAGE_NOACCESS);
    if (!va || !meta) {
        if (va) VirtualFree(va, 0, MEM_RELEASE);
        if (meta) VirtualFree(meta, 0, MEM_RELEASE);
        return false;
    }
    g.base           = reinterpret_cast<uintptr_t>(va);
    g.end            = g.base + (va_bytes & ~(kPage - 1u));
    g.next           = g.base;
    g.min_block      = min_block < 16u ? 16u : min_block;
    g.blocks         = static_cast<Block*>(meta);
    g.meta_committed = 0;
    g.count.store(0, std::memory_order_release);
    g.log_fn         = log_fn;
    g.exe_base       = exe_base;
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&on_exception), &self);
    g.self_base = reinterpret_cast<uintptr_t>(self);
    g_allocs = 0; g_frees = 0; g_reallocs = 0; g_exhausted = 0; g_live_bytes = 0; g_faults = 0; g_write_faults = 0;
    g_has_last = false;
    g.veh = AddVectoredExceptionHandler(1, &on_exception);
    return g.veh != nullptr;
}

void arena_shutdown() noexcept {
    if (!g.base) return;
    if (g.veh) RemoveVectoredExceptionHandler(g.veh);
    VirtualFree(reinterpret_cast<void*>(g.base), 0, MEM_RELEASE);
    VirtualFree(g.blocks, 0, MEM_RELEASE);
    g.veh = nullptr; g.blocks = nullptr; g.base = g.end = g.next = 0;
    g.count.store(0, std::memory_order_release);
}

bool arena_owns(const void* p) noexcept {
    const auto a = reinterpret_cast<uintptr_t>(p);
    return a >= g.base && a < g.end;
}

void* arena_alloc(size_t size) noexcept {
    if (!g.base || size == 0 || size > g.end - g.base) return nullptr;
    const size_t pages = (size + kPage - 1u) / kPage;
    const size_t bytes = pages * kPage;

    AcquireSRWLockExclusive(&g.lock);
    const size_t idx = g.count.load(std::memory_order_relaxed);
    bool ok = idx < kMaxBlocks && g.end - g.next >= bytes + kPage;
    if (ok && idx >= g.meta_committed) {
        ok = VirtualAlloc(&g.blocks[idx], kMetaChunk * sizeof(Block), MEM_COMMIT, PAGE_READWRITE) != nullptr;
        if (ok) g.meta_committed = idx + kMetaChunk;
    }
    if (ok) ok = VirtualAlloc(reinterpret_cast<void*>(g.next), bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr;
    if (!ok) {
        ReleaseSRWLockExclusive(&g.lock);
        g_exhausted.fetch_add(1u, std::memory_order_relaxed);
        return nullptr;
    }
    Block& b     = g.blocks[idx];
    b.first_page = g.next;
    b.pages      = pages;
    b.size       = size;
    b.user       = g.next + bytes - ((size + 15u) & ~size_t{15u}); // 16-aligned, ends at the guard page
    b.live.store(1u, std::memory_order_relaxed);
    RtlCaptureStackBackTrace(1, static_cast<DWORD>(kMaxFrames), b.alloc_stack, nullptr);
    g.next += bytes + kPage;
    g.count.store(idx + 1u, std::memory_order_release);
    ReleaseSRWLockExclusive(&g.lock);

    g_allocs.fetch_add(1u, std::memory_order_relaxed);
    g_live_bytes.fetch_add(size, std::memory_order_relaxed);
    return reinterpret_cast<void*>(b.user);
}

void arena_free(void* p) noexcept {
    Block* const b = find_block(reinterpret_cast<uintptr_t>(p));
    if (!b || b->user != reinterpret_cast<uintptr_t>(p)) return;
    if (b->live.exchange(0u, std::memory_order_acq_rel) == 0u) {
        CONTEXT ctx{};
        RtlCaptureContext(&ctx);
        report(FaultKind::double_free, false, b->user, b, &ctx);
        return;
    }
    b->free_tid = GetCurrentThreadId();
    RtlCaptureStackBackTrace(1, static_cast<DWORD>(kMaxFrames), b->free_stack, nullptr);
    g_live_bytes.fetch_sub(b->size, std::memory_order_relaxed);
    VirtualFree(reinterpret_cast<void*>(b->first_page), b->pages * kPage, MEM_DECOMMIT);
    g_frees.fetch_add(1u, std::memory_order_relaxed);
}

size_t arena_block_size(const void* p) noexcept {
    const Block* const b = find_block(reinterpret_cast<uintptr_t>(p));
    return (b && b->user == reinterpret_cast<uintptr_t>(p) && b->live.load(std::memory_order_acquire)) ? b->size : 0u;
}

Stats arena_stats() noexcept {
    Stats s{};
    s.allocs = g_allocs; s.frees = g_frees; s.reallocs = g_reallocs; s.exhausted = g_exhausted;
    s.faults = g_faults; s.write_faults = g_write_faults; s.live_bytes = g_live_bytes;
    s.va_used = g.next - g.base;
    return s;
}

bool last_fault(FaultReport* out) noexcept {
    AcquireSRWLockShared(&g_report_lock);
    const bool has = g_has_last;
    if (has && out) *out = g_last;
    ReleaseSRWLockShared(&g_report_lock);
    return has;
}

// ============================================================================
// Game heap detours (same audited UCRT targets as opt_allocator)
// ============================================================================
namespace {

using FnMalloc  = void*  (__cdecl*)(size_t);
using FnCalloc  = void*  (__cdecl*)(size_t, size_t);
using FnRealloc = void*  (__cdecl*)(void*, size_t);
using FnFree    = void   (__cdecl*)(void*);
using FnMsize   = size_t (__cdecl*)(void*);

FnMalloc  o_malloc  = nullptr;
FnCalloc  o_calloc  = nullptr;
FnRealloc o_realloc = nullptr;
FnFree    o_free    = nullptr;
FnMsize   o_msize   = nullptr;

inline bool guarded_size(size_t n) noexcept { return n >= g.min_block && n <= kHeapMaxReq; }

void* __cdecl hk_malloc(size_t n) noexcept {
    if (guarded_size(n)) {
        if (void* p = arena_alloc(n)) return p;
    }
    return o_malloc(n);
}

void* __cdecl hk_calloc(size_t c, size_t n) noexcept {
    if (c != 0 && n <= kHeapMaxReq / c && guarded_size(c * n)) {
        if (void* p = arena_alloc(c * n)) return p;
    }
    return o_calloc(c, n);
}

void __cdecl hk_free(void* p) noexcept {
    if (arena_owns(p)) { arena_free(p); return; }
    if (p && heap_quarantine::active() && heap_quarantine::put(p, o_msize(p))) return;
    o_free(p);
}

size_t __cdecl hk_msize(void* p) noexcept {
    return arena_owns(p) ? arena_block_size(p) : o_msize(p);
}

void* __cdecl hk_realloc(void* p, size_t n) noexcept {
    if (!p) {
        void* const fresh = (n >= g.min_realloc && n <= kHeapMaxReq) ? arena_alloc(n) : nullptr;
        return fresh ? fresh : hk_malloc(n);
    }
    const bool ours = arena_owns(p);
    const bool wanted = guarded_size(n) || (n >= g.min_realloc && n <= kHeapMaxReq);
    if (n > kHeapMaxReq || n == 0 || (!ours && !wanted && !heap_quarantine::active())) {
        if (!ours) return o_realloc(p, n);
        if (n == 0) arena_free(p);
        return nullptr;
    }
    void* q = wanted ? arena_alloc(n) : nullptr; // Always move, so stale pointers are exposed
    if (!q) q = o_malloc(n);
    if (!q) return nullptr;
    const size_t old = ours ? arena_block_size(p) : o_msize(p);
    std::memcpy(q, p, old < n ? old : n);
    hk_free(p);
    g_reallocs.fetch_add(1u, std::memory_order_relaxed);
    return q;
}

} // namespace

OptModuleResult init_diag_heap_guard(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "diag_heap_guard";
    if (!mts_env_bool(L"MTS_DIAG_HEAP_GUARD", false)) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_DIAG_HEAP_GUARD=0)");
        return res;
    }
    res.enabled = true;
    size_t n = 0;
    const AllocatorHookSpec* const spec = get_stellaris_allocator_hook_specs(&n);
    if (get_opt_allocator_stats().installed || !ctx.exe_base || n < 5u) {
        std::snprintf(res.summary, sizeof(res.summary), "refused: MTS_OPT_ALLOCATOR=1 or no game image");
        return res;
    }
    const int min_block = mts_env_int(L"MTS_DIAG_HEAP_GUARD_MIN", 65536);
    const int min_grow  = mts_env_int(L"MTS_DIAG_HEAP_GUARD_REALLOC_MIN", 256);
    const int park_mb   = mts_env_int(L"MTS_DIAG_HEAP_GUARD_QUARANTINE_MB", 0);
    const int va_gb     = mts_env_int(L"MTS_DIAG_HEAP_GUARD_VA_GB", 64);
    if (min_block < 1024 || min_grow < 16 || va_gb < 1 || va_gb > 1024 ||
        !arena_init(static_cast<size_t>(va_gb) << 30, static_cast<size_t>(min_block), ctx.log_fn, ctx.exe_base)) {
        std::snprintf(res.summary, sizeof(res.summary), "failed: arena min=%d va=%dGB", min_block, va_gb);
        return res;
    }

    g.min_realloc = static_cast<size_t>(min_grow);

    // Consumers first. Producers stay unhooked unless every consumer understands arena blocks.
    struct { size_t i; void* fn; void** orig; } const plan[] = {
        { 0u, reinterpret_cast<void*>(&hk_free),    reinterpret_cast<void**>(&o_free)    },
        { 1u, reinterpret_cast<void*>(&hk_realloc), reinterpret_cast<void**>(&o_realloc) },
        { 2u, reinterpret_cast<void*>(&hk_msize),   reinterpret_cast<void**>(&o_msize)   },
        { 3u, reinterpret_cast<void*>(&hk_malloc),  reinterpret_cast<void**>(&o_malloc)  },
        { 4u, reinterpret_cast<void*>(&hk_calloc),  reinterpret_cast<void**>(&o_calloc)  },
    };
    for (const auto& h : plan) {
        const AllocatorHookSpec& s = spec[h.i];
        if (std::memcmp(reinterpret_cast<const void*>(ctx.exe_base + s.rva), s.expected_sig, s.sig_len) != 0) {
            res.hooks_failed = 1u;
            std::snprintf(res.summary, sizeof(res.summary), "aborted: %s signature mismatch", s.name);
            return res;
        }
    }
    // hk_realloc can reach hk_malloc before the producer hooks exist, so seed those originals.
    o_malloc = reinterpret_cast<FnMalloc>(ctx.exe_base + spec[3].rva);
    for (const auto& h : plan) {
        const AllocatorHookSpec& s = spec[h.i];
        if (!mts_install_detour(s.name, ctx.exe_base + s.rva, h.fn, h.orig, s.expected_sig, s.sig_len)) {
            ++res.hooks_failed;
            break;
        }
        ++res.hooks_ok;
    }
    res.installed = res.hooks_ok == 5u;
    const bool parked = res.installed && park_mb > 0 && park_mb <= 4096 &&
                        heap_quarantine::init(static_cast<size_t>(park_mb) << 20, o_free, ctx.log_fn, ctx.exe_base);
    std::snprintf(res.summary, sizeof(res.summary), "%s min=%d realloc_min=%d quarantine=%dMB va=%dGB hooks=%u/5",
                  res.installed ? "ACTIVE (diagnostic build, slow)" : "partial", min_block, min_grow,
                  parked ? park_mb : 0, va_gb, res.hooks_ok);
    return res;
}

void shutdown_diag_heap_guard(bool process_terminating) {
    const Stats s = arena_stats();
    if (heap_quarantine::active() && g.log_fn) {
        heap_quarantine::check_all();
        const heap_quarantine::Stats q = heap_quarantine::stats();
        g.log_fn("HEAPGUARD quarantine stale_writes=%u parked=%llu checked=%llu", q.hits, q.parked, q.checked);
    }
    if (g.log_fn) {
        g.log_fn("HEAPGUARD summary faults=%u writes=%u allocs=%llu frees=%llu reallocs=%llu exhausted=%llu live=%lluMB va=%lluMB",
                 s.faults, s.write_faults, s.allocs, s.frees, s.reallocs, s.exhausted, s.live_bytes >> 20, s.va_used >> 20);
    }
    (void)process_terminating; // The arena outlives us: the game still holds blocks from it.
}

} // namespace mts::heap_guard
