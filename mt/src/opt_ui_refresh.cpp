#include "opt_ui_refresh.h"

#include "game_code.h"
#include "game_table.h"
#include "stub_call.h"
#include "ui_refresh.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>

namespace mts::ui_refresh {
namespace {

using game::field;

constexpr uint32_t kList   = 0x01405c60u; // update of the list, once per frame
constexpr uint32_t kRound  = 0x003d0546u; // once per frame: reads how many buttons to go through
constexpr uint32_t kButton = 0x0102b760u; // update of one button that can be seen (hooked for VERIFY only)
constexpr uint32_t kCreate = 0x0102be50u; // a new button is added to the ones to go through

constexpr uint32_t kButtonCount = 0x02ab118cu; // int
constexpr uint8_t  kReadCount[7] = { 0x4c, 0x63, 0x3d, 0x3f, 0x0c, 0x6e, 0x02 }; // at kRound: movsxd r15, [kButtonCount]

constexpr size_t kListStamp    = 0x0e0; // double: time of the last refresh, read at 0x01405C9F
constexpr size_t kButtonShown  = 0x009; // bool, written by show (0x01E16C60) and hide (0x01E16BF0)
constexpr size_t kButtonLocked = 0x118; // bool: stays hidden whoever shows it, 0x01DF0AF0
constexpr size_t kButtonState  = 0x11c; // int, 3 = greyed out, 0x01DF0A90

constexpr int      kListPart = 65;    // the list is right of this percentage of the window
constexpr uint64_t kLogEvery = 2000u; // frames

constexpr game::Code kListCode      = { kList, 0x01405fdau, 0xb60a759dd3c22a32ull };
constexpr game::Code kButtonCodes[] = {
    { 0x003d0543u, 0x003d0585u, 0xbb453733d75f206bull },
    { kButton, 0x0102be49u, 0x473d191f904aecf2ull },
    { kCreate, 0x0102c032u, 0x81e2cc1f1cf65586ull },
};

using UpdateFn = void(__fastcall*)(uint8_t* self);
using CreateFn = void*(__fastcall*)(void* where, int at, void* button);
UpdateFn  o_list = nullptr, o_button = nullptr;
CreateFn  o_create = nullptr;
MtLogFn   g_log    = nullptr;
bool      g_verify = false;
double    g_ms_per_tick = 0.0;
uintptr_t g_exe    = 0;

uint64_t g_frames = 0;
uint64_t g_buttons_late = 0; // VERIFY: rounds that would have been left out, but changed what is shown

double now_ms() noexcept {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * g_ms_per_tick;
}

UiRefresh::Input read_input() noexcept {
    UiRefresh::Input in;
    const HWND wnd = GetForegroundWindow();
    DWORD      pid = 0;
    if (!wnd || !GetWindowThreadProcessId(wnd, &pid) || pid != GetCurrentProcessId()) return in;
    for (const int key : { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON }) in.used = (GetAsyncKeyState(key) & 0x8001) != 0 || in.used;
    // Every key press flips the lowest bit of that key, so a short one between two looks is seen too.
    static BYTE before[256];
    BYTE        keys[256];
    if (GetKeyboardState(keys) && std::memcmp(keys, before, sizeof(keys)) != 0) {
        std::memcpy(before, keys, sizeof(keys));
        in.used = true;
    }
    POINT at;
    RECT  area;
    if (GetCursorPos(&at) && ScreenToClient(wnd, &at) && GetClientRect(wnd, &area)) {
        in.over_list = at.x * 100 >= area.right * kListPart && at.x < area.right && at.y >= 0 && at.y < area.bottom;
    }
    return in;
}

void report() noexcept {
    const UiRefresh& s = g_ui_refresh;
    if (g_log) {
        g_log("UIREFRESH list_runs=%llu list_skipped=%llu button_runs=%llu button_skipped=%llu verify=%d buttons_late=%llu",
              static_cast<unsigned long long>(s.list_runs), static_cast<unsigned long long>(s.list_skipped),
              static_cast<unsigned long long>(s.button_runs), static_cast<unsigned long long>(s.button_skipped),
              g_verify ? 1 : 0, static_cast<unsigned long long>(g_buttons_late));
    }
}

// --- The list on the right -------------------------------------------------------------------

void __fastcall hk_list(uint8_t* self) {
    UiRefresh& s = g_ui_refresh;
    if (s.skip_list(field<double>(self, kListStamp), now_ms()) && !g_verify) return;
    o_list(self);
    s.list_ran(field<double>(self, kListStamp), now_ms());
}

// --- Buttons added by mods -------------------------------------------------------------------

bool g_left_out = false; // VERIFY: this round would have been left out

// The game asks how many buttons to go through; 0 leaves the round out.
int __fastcall hk_round() noexcept {
    if (++g_frames % kLogEvery == 0u) report();
    g_left_out = g_ui_refresh.skip_buttons(now_ms());
    return g_left_out && !g_verify ? 0 : *reinterpret_cast<const int*>(g_exe + kButtonCount);
}

void* __fastcall hk_create(void* where, int at, void* button) {
    g_ui_refresh.button_created();
    return o_create(where, at, button);
}

void __fastcall hk_button(uint8_t* self) {
    const auto shown = [self] {
        return static_cast<uint64_t>(field<uint32_t>(self, kButtonState)) << 16 | field<uint8_t>(self, kButtonLocked) << 8 |
               field<uint8_t>(self, kButtonShown);
    };
    const uint64_t before = shown();
    o_button(self);
    if (g_left_out && shown() != before) ++g_buttons_late;
}

template <class Fn>
bool install(uintptr_t exe_base, const char* name, uint32_t at, Fn hook, Fn* original) {
    return mts_install_detour(name, exe_base + at, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(original), nullptr, 0);
}

} // namespace

bool ask_for_count(uintptr_t at, const uint8_t (&before)[7], int(__fastcall* count)()) {
    uint8_t stub[32] = {
        0x48, 0x83, 0xec, 0x28,             // sub  rsp, 28h
        0xff, 0x15, 0x0e, 0x00, 0x00, 0x00, // call [stub + 24]
        0x48, 0x83, 0xc4, 0x28,             // add  rsp, 28h
        0x4c, 0x63, 0xf8,                   // movsxd r15, eax
        0xc3,                               // ret
        0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    };
    std::memcpy(stub + 24, &count, sizeof(count));
    return install_stub_call("ui_refresh_round", at, before, stub);
}

OptModuleResult init_opt_ui_refresh(const MtContext& ctx) {
    OptModuleResult res{};
    res.name       = "opt_ui_refresh";
    const int mask = mts_env_int(L"MTS_OPT_UI_REFRESH_MASK", 0) & 3;
    if (mask == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_UI_REFRESH_MASK=0)");
        return res;
    }
    res.enabled = true;
    const uintptr_t exe = ctx.exe_base;
    if (!exe || !game::same_code(exe, kListCode) || !game::same_code(exe, kButtonCodes)) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    g_ms_per_tick = 1000.0 / static_cast<double>(freq.QuadPart);
    g_log         = ctx.log_fn;
    g_exe         = exe;
    g_verify      = mts_env_bool(L"MTS_OPT_UI_REFRESH_VERIFY", false);
    UiRefresh& s  = g_ui_refresh;
    s.read_input  = &read_input;
    // The times stay 0, which is the original pace, until the hooks are in place.
    const bool list    = (mask & 1) != 0 && install(exe, "ui_refresh_list", kList, &hk_list, &o_list);
    const bool buttons = (mask & 2) != 0 && install(exe, "ui_refresh_create", kCreate, &hk_create, &o_create) &&
                         (!g_verify || install(exe, "ui_refresh_button", kButton, &hk_button, &o_button)) &&
                         ask_for_count(exe + kRound, kReadCount, &hk_round);
    if (list) s.list_ms = std::clamp(mts_env_int(L"MTS_OPT_UI_REFRESH_LIST_MS", 300), 100, 1000);
    if (buttons) s.button_ms = std::clamp(mts_env_int(L"MTS_OPT_UI_REFRESH_BUTTON_MS", 250), 0, 1000);
    const int on     = (list ? 1 : 0) | (buttons ? 2 : 0);
    res.hooks_ok     = static_cast<uint32_t>(std::popcount(static_cast<unsigned>(on)));
    res.hooks_failed = static_cast<uint32_t>(std::popcount(static_cast<unsigned>(mask & ~on)));
    res.installed    = on != 0;
    std::snprintf(res.summary, sizeof(res.summary), "%s list=%.0fms buttons=%.0fms verify=%d", res.hooks_failed ? "INCOMPLETE" : "ACTIVE",
                  s.list_ms, s.button_ms, g_verify ? 1 : 0);
    return res;
}

void shutdown_opt_ui_refresh(bool process_terminating) {
    (void)process_terminating; // Detours are removed centrally by mts_uninstall_all_detours().
    report();
    g_ui_refresh.list_ms = g_ui_refresh.button_ms = 0.0;
}

void append_opt_ui_refresh_json(char* buf, size_t buf_cap, size_t* pos) {
    const UiRefresh& s = g_ui_refresh;
    mts_json_appendf(buf, buf_cap, pos,
                     "{\"enabled\": true, \"list_runs\": %llu, \"list_skipped\": %llu, \"button_runs\": %llu, \"button_skipped\": %llu, "
                     "\"buttons_late\": %llu}",
                     static_cast<unsigned long long>(s.list_runs), static_cast<unsigned long long>(s.list_skipped),
                     static_cast<unsigned long long>(s.button_runs), static_cast<unsigned long long>(s.button_skipped),
                     static_cast<unsigned long long>(g_buttons_late));
}

} // namespace mts::ui_refresh
