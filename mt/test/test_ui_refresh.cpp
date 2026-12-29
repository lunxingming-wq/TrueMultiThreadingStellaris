// Unit tests for opt_ui_refresh: the pace is driven with a made-up clock and player.
#include "opt_ui_refresh.h"
#include "ui_refresh.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <windows.h>

using namespace mts;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

static UiRefresh::Input g_input;
static UiRefresh::Input input() { // a click between two looks is remembered, as GetAsyncKeyState does
    const UiRefresh::Input in = g_input;
    g_input.used = false;
    return in;
}

static std::unique_ptr<UiRefresh> make(double list_ms, double button_ms) {
    g_input = {};
    auto s = std::make_unique<UiRefresh>();
    s->read_input = &input;
    s->list_ms    = list_ms;
    s->button_ms  = button_ms;
    return s;
}

// The list as the game updates it: 0x01405C60 refreshes when more than 0.1 s have passed.
struct List {
    double stamp = 0.0;
    int    refreshes = 0;
    double oldest = 0.0; // greatest age that was ever shown

    void frame(UiRefresh& s, double now) {
        if (!s.skip_list(stamp, now)) {
            if (stamp < 0.01 || now / 1000.0 - stamp > 0.1) {
                stamp = now / 1000.0;
                ++refreshes;
            }
            s.list_ran(stamp, now);
        }
        oldest = std::max(oldest, now - stamp * 1000.0);
    }
};

static void test_list() {
    constexpr double kFrame = 48.0, kStart = 5000.0;
    const auto run = [](UiRefresh& s, List& l, double from, double to) { for (double t = from; t < to; t += kFrame) l.frame(s, t); };

    auto off = make(0.0, 0.0);
    List a;
    run(*off, a, kStart, kStart + 48000.0);
    auto on = make(300.0, 0.0);
    List b;
    run(*on, b, kStart, kStart + 48000.0);
    check(off->list_skipped == 0u && a.refreshes == 334, "time 0 leaves the original pace: every third frame");
    check(b.refreshes == 143 && b.oldest < 300.0 + kFrame, "300 ms: every seventh frame, never older than 300 ms and a frame");
    check(static_cast<int>(on->list_runs) == b.refreshes, "counts the refreshes that ran");

    auto over = make(300.0, 0.0);
    g_input.over_list = true;
    List c;
    run(*over, c, kStart, kStart + 48000.0);
    check(c.refreshes == a.refreshes && over->list_skipped == 0u, "original pace while the cursor is over the list");
    g_input.over_list = false;
    run(*over, c, kStart + 48000.0, kStart + 96000.0);
    check(over->list_skipped > 0u, "slower again after the cursor has left");

    auto click = make(300.0, 0.0);
    List d;
    run(*click, d, kStart, kStart + 1000.0);
    g_input.used = true;
    d.frame(*click, kStart + 1000.0);
    const auto skipped = click->list_skipped;
    run(*click, d, kStart + 1048.0, kStart + 1490.0);
    check(click->list_skipped == skipped, "original pace for half a second after a click");
    run(*click, d, kStart + 1520.0, kStart + 3000.0);
    check(click->list_skipped > skipped, "and slower again afterwards");

    auto reset = make(300.0, 0.0);
    List e;
    run(*reset, e, kStart, kStart + 4000.0);
    e.stamp = 0.0;
    const int before = e.refreshes;
    e.frame(*reset, kStart + 4010.0);
    check(e.refreshes == before + 1, "a refresh the game asks for is never held back");
}

static void test_buttons() {
    std::mt19937 rng(7);
    auto s = make(0.0, 250.0);
    double now = 1000.0, last = 0.0, oldest = 0.0, used = -1e9;
    bool   late_after_use = false, late_new = false;
    uint64_t rounds = 0;
    for (int frame = 0; frame < 20000; ++frame) {
        now += 5.0 + rng() % 90u;
        if (rng() % 50u == 0u) {
            g_input.used = true;
            used = now;
        }
        const bool created = rng() % 40u == 0u;
        if (created) s->button_created();
        ++rounds;
        const bool skipped = s->skip_buttons(now);
        late_after_use = late_after_use || (skipped && now - used >= UiRefresh::kPollMs && now - used < UiRefresh::kAfterUse);
        late_new       = late_new || (skipped && created);
        if (!skipped) last = now;
        oldest = std::max(oldest, now - last);
    }
    check(oldest < 250.0, "what a button shows is never older than 250 ms when it is drawn");
    check(!late_after_use, "buttons are current during and after a click or a key");
    check(!late_new, "a new button is updated in the frame that first goes through it");
    check(s->button_runs + s->button_skipped == rounds && s->button_skipped > rounds / 3u, "and many rounds are left out");

    auto t = make(0.0, 250.0);
    check(!t->skip_buttons(10.0) && t->skip_buttons(20.0), "the first round is never left out, the next one is");
    check(!t->skip_buttons(5.0), "a clock that jumps back does no harm");

    auto zero = make(0.0, 0.0);
    zero->button_created();
    check(!zero->skip_buttons(10.0) && !zero->skip_buttons(11.0) && zero->button_runs == 0u, "time 0 leaves nothing out");
}

static int g_count = 0, g_asked = 0;
static int __fastcall count() {
    ++g_asked;
    volatile double noise[8] = { 1.0, 2.0 }; // uses registers a function may change
    for (int i = 2; i < 8; ++i) noise[i] = noise[i - 1] * noise[i - 2] + 0.5;
    return noise[7] > 0.0 ? g_count : -1;
}

// A function like the place in the game: a loop count is read into r15, tested and used.
static void test_count() {
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    const uint8_t code[] = {
        0x41, 0x57,                               // push r15
        0x53,                                     // push rbx
        0x48, 0x83, 0xec, 0x28,                   // sub  rsp, 28h
        0x48, 0x8b, 0xd9,                         // mov  rbx, rcx
        0x4c, 0x63, 0x3d, 0xef, 0x00, 0x00, 0x00, // movsxd r15, [mem + 100h]
        0x4d, 0x85, 0xff,                         // test r15, r15
        0x7e, 0x06,                               // jle  +6
        0x49, 0x8d, 0x04, 0x1f,                   // lea  rax, [r15 + rbx]
        0xeb, 0x03,                               // jmp  +3
        0x48, 0x31, 0xc0,                         // xor  rax, rax
        0x48, 0x83, 0xc4, 0x28,                   // add  rsp, 28h
        0x5b,                                     // pop  rbx
        0x41, 0x5f,                               // pop  r15
        0xc3,                                     // ret
    };
    std::memcpy(mem, code, sizeof(code));
    *reinterpret_cast<int*>(mem + 0x100) = 1297;
    const auto run = reinterpret_cast<int64_t(__fastcall*)(int64_t)>(mem);
    check(run(1000) == 2297, "the made-up function counts to 1297");
    uint8_t before[7];
    std::memcpy(before, mem + 10, sizeof(before));
    const uint8_t other[7] = { 0x4c, 0x63, 0x3d, 0, 0, 0, 0 };
    check(!ui_refresh::ask_for_count(reinterpret_cast<uintptr_t>(mem) + 10u, other, &count) && run(1000) == 2297, "other code is left alone");
    check(ui_refresh::ask_for_count(reinterpret_cast<uintptr_t>(mem) + 10u, before, &count), "the count is asked for instead");
    g_count = 40;
    check(run(1000) == 1040 && g_asked == 1, "and used");
    g_count = 0;
    check(run(1000) == 0 && g_asked == 2, "0 leaves the loop out");
    mts_uninstall_all_detours();
    check(run(1000) == 2297 && g_asked == 2, "taken back on unload");
    VirtualFree(mem, 0, MEM_RELEASE);
}

static void test_init() {
    MtContext ctx;
    SetEnvironmentVariableW(L"MTS_OPT_UI_REFRESH_MASK", nullptr);
    auto r = ui_refresh::init_opt_ui_refresh(ctx);
    check(!r.enabled && !r.installed, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_UI_REFRESH_MASK", L"3");
    r = ui_refresh::init_opt_ui_refresh(ctx);
    check(r.enabled && !r.installed && r.hooks_failed == 1u, "stays off without the game");
    const size_t size = 0x01406000u;
    void* const  fake = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    ctx.exe_base = reinterpret_cast<uintptr_t>(fake);
    r = ui_refresh::init_opt_ui_refresh(ctx);
    check(fake && !r.installed && g_ui_refresh.list_ms == 0.0 && g_ui_refresh.button_ms == 0.0, "stays off when the game code differs");
    VirtualFree(fake, 0, MEM_RELEASE);
}

int main() {
    test_list();
    test_buttons();
    test_count();
    test_init();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
