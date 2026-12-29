// Unit tests for diag_heap_guard: placement, overrun, use after free, double free, threads.
#include "diag_heap_guard.h"
#include "heap_quarantine.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>

using namespace mts::heap_guard;

static int g_pass = 0, g_fail = 0;
static std::string g_log;
static void log_line(const char* fmt, ...) {
    char b[1024]; va_list a; va_start(a, fmt); std::vsnprintf(b, sizeof(b), fmt, a); va_end(a);
    g_log += b; g_log += '\n';
}
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}
__declspec(noinline) static void poke(volatile uint32_t* p, uint32_t v) { *p = v; }
__declspec(noinline) static uint32_t peek(const volatile uint32_t* p) { return *p; }

static std::atomic<int> g_released{0};
static void __cdecl release_block(void* p) { ++g_released; std::free(p); }

static void test_quarantine() {
    namespace hq = mts::heap_quarantine;
    check(!hq::put(&g_pass, 64), "quarantine is off by default");
    check(hq::init(size_t{4} << 20, &release_block, &log_line, 0), "quarantine starts");
    check(!hq::put(&g_pass, 16) && !hq::put(&g_pass, 65536), "sizes outside the range stay with the caller");

    int taken = 0;
    std::vector<std::thread> th;
    std::atomic<int> puts{0};
    for (int k = 0; k < 8; ++k) th.emplace_back([&puts, k] {
        for (int i = 0; i < 20000; ++i) {
            const size_t n = 32u + static_cast<size_t>((i * 41 + k * 977) % 1500);
            if (hq::put(std::malloc(n), n)) ++puts;
        }
    });
    for (auto& x : th) x.join();
    taken = puts;
    check(taken == 160000 && hq::stats().hits == 0 && g_released > 0, "eight threads park blocks without false reports");

    auto* p = static_cast<uint32_t*>(std::malloc(288));
    std::memset(p, 0, 288);
    p[0] = 0x1234u;
    hq::put(p, 288);
    poke(p + 4, 0xfc39u);                     // Offset 16, the shape seen in the crash dumps
    hq::check_all();
    hq::Hit h{};
    check(hq::last_hit(&h) && h.block == reinterpret_cast<uintptr_t>(p) && h.size == 288 && h.offset == 16 &&
          static_cast<uint32_t>(h.value) == 0xfc39u && h.first == 0x1234u, "stale write is reported with value, offset and old first word");
    p[4] = 0xDDDDDDDDu;
    auto* q = static_cast<uint8_t*>(std::malloc(45));
    hq::put(q, 45);
    q[44] = 7;
    hq::check_all();
    check(hq::last_hit(&h) && h.block == reinterpret_cast<uintptr_t>(q) && h.offset == 44, "tail bytes are checked");
    q[44] = 0xDD;
    hq::shutdown();
    check(g_released == taken + 2 && !hq::active(), "every parked block is released exactly once");
}

int main() {
    test_quarantine();
    check(arena_init(size_t{1} << 30, 4096, &log_line, 0), "arena reserves");
    FaultReport f{};

    bool placed = true;
    for (size_t n : { size_t{4096}, size_t{4097}, size_t{65536}, size_t{73520 * 16}, size_t{100001} }) {
        auto* p = static_cast<uint8_t*>(arena_alloc(n));
        placed = placed && p && (reinterpret_cast<uintptr_t>(p) & 15u) == 0 && arena_block_size(p) == n && p[0] == 0 && p[n - 1] == 0;
        if (p) { std::memset(p, 0xAB, n); arena_free(p); placed = placed && arena_block_size(p) == 0; }
    }
    check(placed, "blocks are aligned, zeroed, sized and fully writable");
    check(arena_stats().faults == 0, "valid use reports nothing");

    // The suspected bug shape: 16-byte slots, stray u32 one slot past the end.
    constexpr size_t slots = 4096;
    auto* t = static_cast<uint32_t*>(arena_alloc(slots * 16));
    poke(t + slots * 4, 0xfc39u);
    check(last_fault(&f) && f.kind == FaultKind::overrun && f.is_write && f.block == reinterpret_cast<uintptr_t>(t) &&
          f.address - f.block == slots * 16, "stray slot write is reported with its offset");
    check(t[slots * 4] == 0xfc39u, "execution continues after an overrun write");

    auto* u = static_cast<uint32_t*>(arena_alloc(65536));
    arena_free(u);
    (void)peek(u + 8);
    check(last_fault(&f) && f.kind == FaultKind::use_after_free && !f.is_write, "read after free is reported");
    poke(u + 8, 1u);
    check(last_fault(&f) && f.kind == FaultKind::use_after_free && f.is_write && f.address == reinterpret_cast<uintptr_t>(u + 8),
          "write after free is still caught after the read opened the page");
    check(g_log.find("freed by tid=") != std::string::npos && g_log.find("alloc ") != std::string::npos, "report names both stacks");

    auto* d = static_cast<uint32_t*>(arena_alloc(8192));
    arena_free(d);
    arena_free(d);
    check(last_fault(&f) && f.kind == FaultKind::double_free, "double free is reported");

    const uint32_t before = arena_stats().faults;
    std::vector<std::thread> th;
    for (int k = 0; k < 8; ++k) th.emplace_back([k] {
        for (int i = 0; i < 400; ++i) {
            const size_t n = 4096u + static_cast<size_t>((i * 37 + k * 911) % 30000);
            auto* p = static_cast<uint8_t*>(arena_alloc(n));
            if (!p) continue;
            std::memset(p, k, n);
            arena_free(p);
        }
    });
    for (auto& x : th) x.join();
    check(arena_stats().faults == before, "eight threads allocate and free without false reports");

    check(arena_alloc(size_t{2} << 30) == nullptr, "oversized request falls back");
    check(!arena_owns(&g_pass) && arena_owns(t), "ownership test");
    arena_shutdown();
    std::printf("diag_heap_guard: %d PASS, %d FAIL\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
