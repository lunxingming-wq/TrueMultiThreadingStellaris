// Unit tests for diag_full_dump: off by default, refuses unknown code, forces the full flag.
#include "diag_full_dump.h"

#include <cstdio>
#include <cstring>
#include <windows.h>

using namespace mts::full_dump;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

int main() {
    // Stand-in image: the real prologue followed by "movzx eax, r9b; ret", which returns the flag.
    constexpr size_t kPage = kWriteMiniDump & ~0xfffu;
    auto* const image = static_cast<uint8_t*>(VirtualAlloc(nullptr, kPage + 0x2000u, MEM_RESERVE, PAGE_NOACCESS));
    check(image && VirtualAlloc(image + kPage, 0x2000u, MEM_COMMIT, PAGE_EXECUTE_READWRITE), "stand-in image");
    if (!image) return 1;
    uint8_t* const fn = image + kWriteMiniDump;
    const uint8_t body[] = { 0x41, 0x0f, 0xb6, 0xc1, 0xc3 };
    std::memcpy(fn + sizeof(kWriteMiniDumpSig), body, sizeof(body));

    mts::MtContext ctx{};
    ctx.exe_base = reinterpret_cast<uintptr_t>(image);

    SetEnvironmentVariableW(L"MTS_DIAG_FULL_DUMP", nullptr);
    mts::OptModuleResult r = init_diag_full_dump(ctx);
    check(!r.enabled && !r.installed && r.hooks_ok == 0u, "off by default");

    SetEnvironmentVariableW(L"MTS_DIAG_FULL_DUMP", L"1");
    r = init_diag_full_dump(ctx);
    check(r.enabled && !r.installed && r.hooks_failed == 1u, "refuses code it does not recognise");

    std::memcpy(fn, kWriteMiniDumpSig, sizeof(kWriteMiniDumpSig));
    const auto write = reinterpret_cast<bool (__fastcall*)(const char*, void*, uint32_t, bool)>(fn);
    check(!write("x", nullptr, 1u, false), "stand-in returns the flag it was given");
    r = init_diag_full_dump(ctx);
    check(r.installed && r.hooks_ok == 1u, "installs on the known prologue");
    check(write("x", nullptr, 1u, false), "a small dump request becomes a full one");
    check(write("x", nullptr, 1u, true), "a full request stays full");

    shutdown_diag_full_dump(false);
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
