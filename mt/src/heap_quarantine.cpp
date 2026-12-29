#include "heap_quarantine.h"

#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace mts::heap_quarantine {
namespace {

constexpr size_t   kClasses    = 11;          // 32 B .. 32 KB, powers of two
constexpr size_t   kShards     = 4;
constexpr size_t   kMaxEntries = 65536;       // Per class, over all shards
constexpr uint32_t kMaxReports = 40;

struct Entry {
    void*    block;
    uint32_t size;
    uint32_t tid;
    uint64_t first;
    void*    stack[kFrames];
};
static_assert(sizeof(Entry) == 64);

struct alignas(64) Ring {
    SRWLOCK lock    = SRWLOCK_INIT;
    Entry*  entries = nullptr;
    size_t  cap     = 0;
    size_t  next    = 0;
};

Ring        g_rings[kClasses][kShards];
void*       g_memory   = nullptr;
ReleaseFn   g_release  = nullptr;
MtLogFn     g_log      = nullptr;
uintptr_t   g_exe      = 0;
std::atomic<bool>     g_active{false};
std::atomic<uint64_t> g_parked{0}, g_checked{0};
std::atomic<uint32_t> g_hits{0};
SRWLOCK     g_hit_lock = SRWLOCK_INIT;
Hit         g_last{};

size_t class_of(size_t size) noexcept { return static_cast<size_t>(std::bit_width(size - 1u)) - 5u; }

void report(const Entry& e, size_t offset) noexcept {
    uint64_t now = 0;
    const size_t word = offset & ~size_t{7};
    const size_t left = e.size - word;
    std::memcpy(&now, static_cast<const char*>(e.block) + word, left < 8u ? left : 8u);
    const uint32_t seq = g_hits.fetch_add(1u, std::memory_order_relaxed);

    AcquireSRWLockExclusive(&g_hit_lock);
    g_last = { reinterpret_cast<uintptr_t>(e.block), e.size, static_cast<uint32_t>(offset), now, e.first };
    if (seq < kMaxReports && g_log) {
        char at[160];
        int  pos = 0;
        for (size_t i = 0; i < kFrames && e.stack[i]; ++i) {
            const uintptr_t a = reinterpret_cast<uintptr_t>(e.stack[i]);
            const bool in_exe = g_exe && a >= g_exe && a < g_exe + 0x03a68000u;
            pos += std::snprintf(at + pos, sizeof(at) - static_cast<size_t>(pos), in_exe ? " exe+%llx" : " %llx",
                                 static_cast<unsigned long long>(in_exe ? a - g_exe : a));
        }
        at[pos] = '\0';
        const bool vt = g_exe && e.first >= g_exe && e.first < g_exe + 0x03a68000u;
        g_log("HEAPGUARD #Q%u stale_write block=%llx size=%u offset=%u now=%016llx low32=%u first=%s%llx freed_by=%u free%s",
              seq + 1u, static_cast<unsigned long long>(g_last.block), e.size, g_last.offset,
              static_cast<unsigned long long>(now), static_cast<uint32_t>(now), vt ? "exe+" : "",
              static_cast<unsigned long long>(vt ? e.first - g_exe : e.first), e.tid, at);
    }
    ReleaseSRWLockExclusive(&g_hit_lock);
}

void check(const Entry& e) noexcept {
    const char* const p = static_cast<const char*>(e.block);
    size_t i = 0;
    for (; i + 8u <= e.size; i += 8u) {
        uint64_t w;
        std::memcpy(&w, p + i, 8u);
        if (w != kPattern) {
            report(e, i + static_cast<size_t>(std::countr_zero(w ^ kPattern)) / 8u);
            return;
        }
    }
    for (; i < e.size; ++i) {
        if (static_cast<uint8_t>(p[i]) != 0xDDu) { report(e, i); return; }
    }
    g_checked.fetch_add(1u, std::memory_order_relaxed);
}

} // namespace

bool init(size_t budget_bytes, ReleaseFn release, MtLogFn log_fn, uintptr_t exe_base) noexcept {
    if (g_active.load(std::memory_order_relaxed) || !release) return false;
    size_t caps[kClasses], total = 0;
    for (size_t c = 0; c < kClasses; ++c) {
        size_t n = budget_bytes / kClasses / (size_t{32} << c);
        if (n > kMaxEntries) n = kMaxEntries;
        caps[c] = n / kShards ? n / kShards : 1u;
        total += caps[c] * kShards;
    }
    g_memory = VirtualAlloc(nullptr, total * sizeof(Entry), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!g_memory) return false;
    Entry* at = static_cast<Entry*>(g_memory);
    for (size_t c = 0; c < kClasses; ++c) {
        for (Ring& r : g_rings[c]) {
            r.entries = at; r.cap = caps[c]; r.next = 0;
            at += caps[c];
        }
    }
    g_release = release; g_log = log_fn; g_exe = exe_base;
    g_parked = 0; g_checked = 0; g_hits = 0;
    g_active.store(true, std::memory_order_release);
    return true;
}

bool active() noexcept { return g_active.load(std::memory_order_acquire); }

bool put(void* p, size_t size) noexcept {
    if (size < kMinSize || size > kMaxSize || !active()) return false;
    Entry e{};
    e.block = p;
    e.size  = static_cast<uint32_t>(size);
    e.tid   = GetCurrentThreadId();
    std::memcpy(&e.first, p, 8u);
    RtlCaptureStackBackTrace(2, static_cast<DWORD>(kFrames), e.stack, nullptr);
    std::memset(p, 0xDD, size);

    Ring& r = g_rings[class_of(size)][(e.tid >> 2) % kShards];
    AcquireSRWLockExclusive(&r.lock);
    const Entry old = r.entries[r.next];
    r.entries[r.next] = e;
    r.next = r.next + 1u == r.cap ? 0u : r.next + 1u;
    ReleaseSRWLockExclusive(&r.lock);

    g_parked.fetch_add(1u, std::memory_order_relaxed);
    if (old.block) {
        check(old);
        g_release(old.block);
    }
    return true;
}

void check_all() noexcept {
    if (!active()) return;
    for (auto& shards : g_rings) {
        for (Ring& r : shards) {
            if (!TryAcquireSRWLockExclusive(&r.lock)) continue; // Owner may have died at process exit
            for (size_t i = 0; i < r.cap; ++i) if (r.entries[i].block) check(r.entries[i]);
            ReleaseSRWLockExclusive(&r.lock);
        }
    }
}

void shutdown() noexcept {
    if (!active()) return;
    check_all();
    g_active.store(false, std::memory_order_release);
    for (auto& shards : g_rings) {
        for (Ring& r : shards) {
            for (size_t i = 0; i < r.cap; ++i) if (r.entries[i].block) g_release(r.entries[i].block);
            r.entries = nullptr; r.cap = 0; r.next = 0;
        }
    }
    VirtualFree(g_memory, 0, MEM_RELEASE);
    g_memory = nullptr;
}

Stats stats() noexcept { return { g_parked.load(), g_checked.load(), g_hits.load() }; }

bool last_hit(Hit* out) noexcept {
    AcquireSRWLockShared(&g_hit_lock);
    if (out) *out = g_last;
    ReleaseSRWLockShared(&g_hit_lock);
    return g_hits.load() != 0u;
}

} // namespace mts::heap_quarantine
