#include "opt_log_lines.h"

#include "game_code.h"
#include "game_table.h"
#include "stub_call.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace mts::log_lines {
namespace {

using game::field;

constexpr uint32_t kReplace = 0x01cf2850u; // of the game's string class
constexpr uint32_t kLoop    = 0x01d036a7u; // before the loop over the line ends, the string is at rsp + 40h
constexpr uint32_t kBehind  = 0x01d03746u; // no register that the loop has changed is read there
constexpr uint8_t  kBefore[7] = { 0x41, 0xbd, 0x01, 0x00, 0x00, 0x00, 0x0f }; // mov r13d, 1; first byte of a nop

constexpr size_t kText  = 0x10; // char[16], or char* for more than 15 characters
constexpr size_t kSize  = 0x20; // size_t
constexpr size_t kRoom  = 0x28; // size_t
constexpr size_t kInside = 16u;

constexpr game::Code kCodes[] = {
    { 0x01d0367eu, 0x01d038dfu, 0xdbf4713eadbf3a10ull },
    { 0x01cf2850u, 0x01cf29e9u, 0x029bf16e25a6b3f2ull },
    { 0x01cf2e80u, 0x01cf2fd8u, 0x268382ffe1a71a94ull },
};

MtLogFn   g_log     = nullptr;
ReplaceFn g_replace = nullptr;
bool      g_verify  = false;
bool      g_active  = false;

std::atomic<uint64_t> g_texts{ 0 }, g_lines{ 0 }, g_longest{ 0 };
std::atomic<uint32_t> g_wrong{ 0 };

std::string_view text_of(const uint8_t* string) noexcept {
    const char* const text = field<size_t>(string, kRoom) >= kInside ? field<const char*>(string, kText) : reinterpret_cast<const char*>(string + kText);
    return { text, field<size_t>(string, kSize) };
}

// What the loop of the game does.
template <class Replace>
void one_by_one(size_t from, Replace&& replace, const auto& find) {
    for (size_t at = find(from); at != std::string::npos; at = find(at + 2u)) replace(at);
}

void check(const std::string& before, const std::string& made) {
    std::string right = before;
    one_by_one(0u, [&right](size_t at) { right.replace(at, 1u, "\r\n", 2u); }, [&right](size_t from) { return right.find('\n', from); });
    if (right != made && g_wrong.fetch_add(1, std::memory_order_relaxed) < 20 && g_log) {
        g_log("LOGLINES WRONG text of %zu characters: %zu instead of %zu", before.size(), made.size(), right.size());
    }
}

} // namespace

std::string with_windows_lines(std::string_view text, size_t line_ends) {
    std::string made;
    made.reserve(text.size() + line_ends);
    for (size_t from = 0; from < text.size();) {
        const size_t end = std::min(text.find('\n', from), text.size());
        made.append(text, from, end - from);
        if (end < text.size()) made.append("\r\n", 2u);
        from = end + 1u;
    }
    return made;
}

void __fastcall convert(uint8_t* string) {
    const std::string_view text = text_of(string);
    const auto             ends = static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
    g_texts.fetch_add(1, std::memory_order_relaxed);
    if (ends == 0) return;
    g_lines.fetch_add(ends, std::memory_order_relaxed);
    for (uint64_t most = g_longest.load(); text.size() > most && !g_longest.compare_exchange_weak(most, text.size());) {}
    std::string made;
    try {
        made = with_windows_lines(text, ends);
        if (g_verify) check(std::string(text), made);
    } catch (...) { // no memory: like the game
        one_by_one(0u, [string](size_t at) { g_replace(string, at, 1u, "\r\n", 2u); }, [string](size_t from) { return text_of(string).find('\n', from); });
        return;
    }
    g_replace(string, 0u, text.size(), made.data(), made.size());
}

void use_replace(ReplaceFn replace, bool verify) {
    g_replace = replace;
    g_verify  = verify;
}

bool install_at(uintptr_t at, const uint8_t (&before)[7], uintptr_t behind) {
    uint8_t stub[40] = {
        0x48, 0x83, 0xc4, 0x08,             // add  rsp, 8   (does not return to where it is called from)
        0x48, 0x8d, 0x4c, 0x24, 0x40,       // lea  rcx, [rsp + 40h]
        0xff, 0x15, 0x09, 0x00, 0x00, 0x00, // call [stub + 24]
        0xff, 0x25, 0x0b, 0x00, 0x00, 0x00, // jmp  [stub + 32]
    };
    const auto work = &convert;
    std::memcpy(stub + 24, &work, sizeof(work));
    std::memcpy(stub + 32, &behind, sizeof(behind));
    return install_stub_call("log_lines", at, before, stub);
}

uint32_t wrong_texts() noexcept { return g_wrong.load(); }

OptModuleResult init_opt_log_lines(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_log_lines";
    if ((mts_env_int(L"MTS_OPT_LOG_LINES_MASK", 0) & 1) == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_LOG_LINES_MASK=0)");
        return res;
    }
    res.enabled = true;
    const uintptr_t exe = ctx.exe_base;
    if (!exe || !game::same_code(exe, kCodes)) {
        res.hooks_failed = 1u;
        std::snprintf(res.summary, sizeof(res.summary), "aborted: game code differs from 4.6.2");
        return res;
    }
    g_log = ctx.log_fn;
    use_replace(reinterpret_cast<ReplaceFn>(exe + kReplace), mts_env_bool(L"MTS_OPT_LOG_LINES_VERIFY", false));
    g_active = res.installed = install_at(exe + kLoop, kBefore, exe + kBehind);
    ++(g_active ? res.hooks_ok : res.hooks_failed);
    std::snprintf(res.summary, sizeof(res.summary), "%s verify=%d", g_active ? "ACTIVE" : "FAILED", g_verify);
    return res;
}

void shutdown_opt_log_lines(bool process_terminating) {
    (void)process_terminating; // The patch is taken back centrally by mts_uninstall_all_detours().
    if (!g_active) return;
    g_active = false;
    if (g_log) {
        g_log("LOGLINES texts=%llu line_ends=%llu longest=%llu verify=%d wrong=%u", static_cast<unsigned long long>(g_texts.load()),
              static_cast<unsigned long long>(g_lines.load()), static_cast<unsigned long long>(g_longest.load()), g_verify, g_wrong.load());
    }
}

void append_opt_log_lines_json(char* buf, size_t buf_cap, size_t* pos) {
    mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": true, \"active\": %s, \"texts\": %llu, \"line_ends\": %llu, \"wrong\": %u}", g_active ? "true" : "false",
                     static_cast<unsigned long long>(g_texts.load()), static_cast<unsigned long long>(g_lines.load()), g_wrong.load());
}

} // namespace mts::log_lines
