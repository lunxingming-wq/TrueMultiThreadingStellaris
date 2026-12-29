// Unit tests for opt_log_lines: a string like the one of the game, and a made-up function that uses it.
#include "opt_log_lines.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <windows.h>

using namespace mts;
using namespace mts::log_lines;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

// The layout of the game: up to 15 characters inside, longer texts on the heap.
struct GameString {
    uint64_t kind[2] = {};
    union {
        char  inside[16];
        char* outside;
    };
    size_t size = 0, room = 15;

    explicit GameString(const std::string& s) { set(s); }
    ~GameString() { drop(); }
    GameString(const GameString&)            = delete;
    GameString& operator=(const GameString&) = delete;

    void drop() {
        if (room > 15) delete[] outside;
        room = 15;
    }
    void set(const std::string& s) {
        drop();
        if (s.size() > 15) {
            room    = s.size();
            outside = new char[room + 1];
        }
        size = s.size();
        std::memcpy(room > 15 ? outside : inside, s.c_str(), size + 1);
    }
    std::string text() const { return { room > 15 ? outside : inside, size }; }
};
static_assert(offsetof(GameString, inside) == 0x10 && offsetof(GameString, size) == 0x20 && offsetof(GameString, room) == 0x28);

static int g_replaced = 0;
static void* __fastcall replace(uint8_t* string, size_t at, size_t n, const char* text, size_t size) {
    auto* const s = reinterpret_cast<GameString*>(string);
    ++g_replaced;
    s->set(s->text().replace(at, n, text, size));
    return string;
}

static std::string like_the_game(std::string s) {
    for (size_t at = 0; (at = s.find('\n', at)) != std::string::npos; at += 2) s.replace(at, 1, "\r\n");
    return s;
}

static std::string converted(const std::string& s) {
    GameString g(s);
    convert(reinterpret_cast<uint8_t*>(&g));
    return g.text();
}

static void test_texts() {
    use_replace(&replace, false);
    check(converted("") == "" && converted("one line") == "one line" && g_replaced == 0, "a text without line ends is not touched");
    check(converted("\n") == "\r\n" && converted("a\n") == "a\r\n" && converted("\n\nb") == "\r\n\r\nb", "short ones");
    check(converted("a\r\nb") == "a\r\r\nb", "a \\r that is there already stays, like in the game");
    check(converted("123456789012345") == "123456789012345" && converted("12345678901234\n") == "12345678901234\r\n", "from inside the string to outside");
    std::mt19937 rng(11);
    bool same = true;
    for (int turn = 0; turn < 60000; ++turn) {
        std::string s;
        const size_t n = rng() % (turn % 100 ? 40u : 3000u);
        for (size_t i = 0; i < n; ++i) s += "\n\n\r\0abcd"[rng() % 8u];
        same = same && converted(s) == like_the_game(s);
    }
    check(same, "60000 random texts: the same as one by one");
    use_replace(&replace, true);
    for (int turn = 0; turn < 2000; ++turn) converted(std::string(rng() % 50u, 'x') + "\n" + std::string(rng() % 50u, '\n'));
    check(wrong_texts() == 0, "verify agrees");
    use_replace(&replace, false);

    std::string big;
    for (int i = 0; i < 14000; ++i) big += "- pop_growth_speed_mult_" + std::to_string(i) + ", Category: Pops, Planets, Countries\n";
    g_replaced = 0;
    const auto from = std::chrono::steady_clock::now();
    const std::string made = converted(big);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    check(g_replaced == 1 && made.size() == big.size() + 14000u && made == with_windows_lines(big, 14000), "14000 lines are put in as one piece");
    std::printf("       (%zu characters in %.1f ms)\n", big.size(), ms);
}

// A function like the place in the game: the string is at rsp + 40h, a loop follows that must be left out.
static void test_place() {
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    const uint8_t code[] = {
        0x41, 0x55,                               // push r13
        0x53,                                     // push rbx
        0x48, 0x81, 0xec, 0x88, 0x00, 0x00, 0x00, // sub  rsp, 88h
        0x48, 0x8b, 0xd9,                         // mov  rbx, rcx
        // the 30h bytes of the string to rsp + 40h
        0x0f, 0x10, 0x01,                         // movups xmm0, [rcx]
        0x0f, 0x10, 0x49, 0x10,                   // movups xmm1, [rcx + 10h]
        0x0f, 0x10, 0x51, 0x20,                   // movups xmm2, [rcx + 20h]
        0x0f, 0x11, 0x44, 0x24, 0x40,             // movups [rsp + 40h], xmm0
        0x0f, 0x11, 0x4c, 0x24, 0x50,             // movups [rsp + 50h], xmm1
        0x0f, 0x11, 0x54, 0x24, 0x60,             // movups [rsp + 60h], xmm2
        0x41, 0xbd, 0x01, 0x00, 0x00, 0x00,       // mov  r13d, 1               <- 39
        0x0f, 0x1f, 0x00,                         // nop
        0x0f, 0x0b,                               // ud2: the loop
        0x0f, 0x10, 0x44, 0x24, 0x40,             // movups xmm0, [rsp + 40h]   <- 50: behind it
        0x0f, 0x10, 0x4c, 0x24, 0x50,             // movups xmm1, [rsp + 50h]
        0x0f, 0x10, 0x54, 0x24, 0x60,             // movups xmm2, [rsp + 60h]
        0x0f, 0x11, 0x03,                         // movups [rbx], xmm0
        0x0f, 0x11, 0x4b, 0x10,                   // movups [rbx + 10h], xmm1
        0x0f, 0x11, 0x53, 0x20,                   // movups [rbx + 20h], xmm2
        0x48, 0x81, 0xc4, 0x88, 0x00, 0x00, 0x00, // add  rsp, 88h
        0x5b,                                     // pop  rbx
        0x41, 0x5d,                               // pop  r13
        0xc3,                                     // ret
    };
    std::memcpy(mem, code, sizeof(code));
    const auto at = reinterpret_cast<uintptr_t>(mem) + 39u;
    uint8_t before[7];
    std::memcpy(before, mem + 39, sizeof(before));
    const uint8_t other[7] = { 0x41, 0xbd, 0x02, 0x00, 0x00, 0x00, 0x0f };
    check(!install_at(at, other, at + 11u) && std::memcmp(mem, code, sizeof(code)) == 0, "other code is left alone");
    check(install_at(at, before, at + 11u), "installed");
    const auto run = reinterpret_cast<void(__fastcall*)(GameString*)>(mem);
    GameString a("one\ntwo\n and a text that is longer than fifteen characters\n"), b("x\ny"), c("none");
    run(&a);
    run(&b);
    run(&c);
    check(a.text() == "one\r\ntwo\r\n and a text that is longer than fifteen characters\r\n" && b.text() == "x\r\ny" && c.text() == "none", "the text is converted and the loop left out");
    mts_uninstall_all_detours();
    check(std::memcmp(mem, code, sizeof(code)) == 0, "taken back on unload");
    VirtualFree(mem, 0, MEM_RELEASE);
}

static void test_init() {
    MtContext ctx;
    SetEnvironmentVariableW(L"MTS_OPT_LOG_LINES_MASK", nullptr);
    check(!init_opt_log_lines(ctx).enabled, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_LOG_LINES_MASK", L"1");
    auto r = init_opt_log_lines(ctx);
    check(r.enabled && !r.installed && r.hooks_failed == 1u, "stays off without the game");
    void* const fake = VirtualAlloc(nullptr, 0x01d04000u, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    ctx.exe_base = reinterpret_cast<uintptr_t>(fake);
    r = init_opt_log_lines(ctx);
    check(fake && !r.installed && r.hooks_failed == 1u, "stays off when the game code differs");
    VirtualFree(fake, 0, MEM_RELEASE);
}

int main() {
    test_texts();
    test_place();
    test_init();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
