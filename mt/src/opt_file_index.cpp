#include "opt_file_index.h"

#include "file_index.h"
#include "file_warmup.h"

#include <algorithm>
#include <cstdio>
#include <intrin.h>
#include <memory>
#include <mutex>
#include <unordered_set>

namespace mts::file_index {
namespace {

constexpr uint32_t kStat      = 0x01d562c0u; // DIR_stat of PhysFS
constexpr uint32_t kOpen      = 0x01d55e30u; // doOpen of PhysFS, mode 'r', 'w' or 'a'
constexpr uint8_t  kStatSig[] = { 0x40, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8d, 0x6c, 0x24, 0x30, 0x48, 0x89, 0x5d, 0x20, 0x4d, 0x8b, 0xf8 };
constexpr uint8_t  kOpenSig[] = { 0x40, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8d, 0x6c, 0x24, 0x30, 0x48, 0x89, 0x5d, 0x20, 0x45, 0x8b, 0xf8 };
constexpr size_t   kLastError = 0x350; // of the thread: gs:[58h] -> first block (the game itself) + 0x350
constexpr uint64_t kLogEvery  = 1u << 17; // questions of one thread
constexpr uint32_t kNotFound  = 0x0b;  // what 0x01D47B10 makes of ERROR_FILE_NOT_FOUND and ERROR_PATH_NOT_FOUND

MtLogFn g_log   = nullptr;
StatFn g_stat   = nullptr;
OpenFn g_open   = nullptr;
Index* g_index  = nullptr; // never freed: threads of the game may still use it at the end
bool   g_verify = false;
bool   g_active = false;
bool   g_lists  = true; // answer "no" from the lists

// Opening files early. Never freed: the threads use it until they are done.
struct Early {
    std::wstring list; // where the names are kept
    FileList     opened;
    Warmup       warmup;
    int          threads = 0;
};
Early*            g_early = nullptr;
std::atomic<bool> g_waiting{ false }; // for the first question of the game, see start_early()

struct alignas(64) Count {
    std::atomic<uint64_t> missing{ 0 }, asked{ 0 };
    uint64_t              unused[6] = {};
};
Count                 g_count[64]; // by thread, so that the threads do not wait for each other here
std::atomic<uint32_t> g_wrong{ 0 };

// TIMING: what opening the files that are there takes.
struct Opens {
    static constexpr double kLimits[] = { 0.1, 0.3, 1.0, 3.0, 10.0 }; // ms

    std::mutex                   lock;
    std::unordered_set<uint64_t> names;
    uint64_t                     opened = 0, failed = 0, again = 0;
    double                       ms = 0.0, failed_ms = 0.0, again_ms = 0.0;
    uint64_t                     by_time[std::size(kLimits) + 1] = {};

    void add(const char* root, const char* name, bool ok, double took) {
        uint64_t key = 0xcbf29ce484222325ull;
        for (const char* part : { root ? root : "", name }) {
            for (; *part; ++part) key = (key ^ static_cast<uint8_t>(*part)) * 0x100000001b3ull;
        }
        const std::lock_guard<std::mutex> g(lock);
        if (!ok) {
            ++failed;
            failed_ms += took;
            return;
        }
        ++opened;
        ms += took;
        size_t i = 0;
        while (i < std::size(kLimits) && took >= kLimits[i]) ++i;
        ++by_time[i];
        if (!names.insert(key).second) {
            ++again;
            again_ms += took;
        }
    }

    void report() {
        const std::lock_guard<std::mutex> g(lock);
        g_log("FILEINDEX opens=%llu ms=%.0f again=%llu again_ms=%.0f failed=%llu failed_ms=%.0f | under 0.1 ms: %llu, 0.3: %llu, 1: %llu, 3: %llu, 10: %llu, more: %llu",
              n(opened), ms, n(again), again_ms, n(failed), failed_ms, n(by_time[0]), n(by_time[1]), n(by_time[2]), n(by_time[3]), n(by_time[4]), n(by_time[5]));
    }

private:
    static unsigned long long n(uint64_t v) noexcept { return v; }
};
Opens* g_opens = nullptr; // never freed, like the index

Count& count() noexcept { return g_count[(GetCurrentThreadId() >> 2) % 64]; }

void set_not_found() noexcept {
    auto* const block = *reinterpret_cast<uint8_t**>(__readgsqword(0x58));
    *reinterpret_cast<uint32_t*>(block + kLastError) = kNotFound;
}

struct Sum {
    uint64_t missing = 0, asked = 0;
};
Sum sum() noexcept {
    Sum s;
    for (const Count& c : g_count) {
        s.missing += c.missing.load(std::memory_order_relaxed);
        s.asked   += c.asked.load(std::memory_order_relaxed);
    }
    return s;
}

void report() {
    const Sum    s = sum();
    const Totals t = g_index->totals();
    if (g_log) {
        g_log("FILEINDEX missing=%llu asked=%llu verify=%d wrong=%u roots=%zu not_used=%zu folders=%zu incomplete=%zu names=%zu",
              static_cast<unsigned long long>(s.missing), static_cast<unsigned long long>(s.asked), g_verify, g_wrong.load(), t.roots, t.not_used, t.folders,
              t.incomplete, t.names);
        if (g_opens) g_opens->report();
        if (g_early) {
            const Warmup::Numbers w = g_early->warmup.numbers();
            g_log("FILEWARMUP listed=%zu opened=%llu game_was_first=%llu gone=%llu ms=%u", w.listed, static_cast<unsigned long long>(w.opened),
                  static_cast<unsigned long long>(w.game_was_first), static_cast<unsigned long long>(w.gone), w.ms);
        }
    }
}

bool missing(const char* root, const char* name) noexcept {
    bool no = false;
    try {
        no = g_index->look(root, name) == Answer::missing && g_lists;
    } catch (...) { // out of memory: ask Windows
    }
    Count& c = count();
    if (((no ? c.missing : c.asked).fetch_add(1, std::memory_order_relaxed) + 1) % kLogEvery == 0) report();
    return no;
}

void report_wrong(const char* what, const char* root, const char* name) noexcept {
    if (g_wrong.fetch_add(1, std::memory_order_relaxed) < 20 && g_log) g_log("FILEINDEX WRONG %s %s%s", what, root, name);
}

// The game is about to open this file, or has done so: nobody has to open it early any more.
void remember(const char* root, const char* name) noexcept {
    try {
        std::wstring path;
        if (g_index->full_path(root, name, path)) g_early->opened.add(path);
    } catch (...) { // no memory: this file is not opened early next time
    }
}

DWORD WINAPI keep_list(void*) {
    try {
        save_when_quiet(g_early->opened, g_early->warmup.files(), g_early->list, 2000, 4, 300, 500); // for ten minutes
    } catch (...) { // no memory: the old list stays
    }
    return 0;
}

// Called by the first question of the game, never while the dll is loaded: every new thread first runs the
// code of the game for new threads (0x021ECD28). Before the runtime library of the game is ready, that code
// takes a lock that is not there yet (0x0334EF90), and the game ends itself. This is how install-1227b
// failed on 2026-12-27: exit code 0xC0000409 half a second after the start.
void start_early() noexcept {
    if (!g_waiting.exchange(false)) return;
    g_early->warmup.start(g_early->threads);
    if (g_log) g_log("FILEWARMUP started threads=%d listed=%zu", g_early->threads, g_early->warmup.numbers().listed);
    if (const HANDLE h = CreateThread(nullptr, 256 * 1024, &keep_list, nullptr, 0, nullptr)) CloseHandle(h);
}

std::wstring list_path(HMODULE dll) {
    wchar_t      name[1024], path[1024];
    const DWORD  n = GetEnvironmentVariableW(L"MTS_OPT_FILE_INDEX_LIST", name, static_cast<DWORD>(std::size(name)));
    if (n == 0 || n >= std::size(name)) wcscpy_s(name, L"stellaris_mt_files.txt");
    if (name[1] == L':') return name;
    const DWORD  m = GetModuleFileNameW(dll, path, static_cast<DWORD>(std::size(path)));
    std::wstring s(path, m < std::size(path) ? m : 0);
    s.resize(s.find_last_of(L'\\') + 1);
    return s + name;
}

void* open_there(const char* root, const char* name, int mode) {
    if (!name) return g_open(root, name, mode);
    if (!g_opens) {
        void* const r = g_open(root, name, mode);
        if (r && g_early) remember(root, name);
        return r;
    }
    LARGE_INTEGER from, to, per_second;
    QueryPerformanceCounter(&from);
    void* const r = g_open(root, name, mode);
    QueryPerformanceCounter(&to);
    QueryPerformanceFrequency(&per_second);
    if (r && g_early) remember(root, name);
    try {
        g_opens->add(root, name, r != nullptr, static_cast<double>(to.QuadPart - from.QuadPart) * 1000.0 / static_cast<double>(per_second.QuadPart));
    } catch (...) { // no memory for the name: not counted
    }
    return r;
}

} // namespace

int __fastcall stat_file(const char* root, const char* name, void* out) {
    if (g_waiting.load(std::memory_order_relaxed)) start_early();
    if (!name || !missing(root, name)) return g_stat(root, name, out);
    if (g_verify) {
        const int r = g_stat(root, name, out);
        if (r) report_wrong("stat", root, name);
        return r;
    }
    set_not_found();
    return 0;
}

void* __fastcall open_file(const char* root, const char* name, int mode) {
    if (g_waiting.load(std::memory_order_relaxed)) start_early();
    if (mode != 'r') {
        try {
            g_index->written(root);
        } catch (...) {
        }
        return g_open(root, name, mode);
    }
    if (!name || !missing(root, name)) return open_there(root, name, mode);
    if (g_verify) {
        void* const r = g_open(root, name, mode);
        if (r) report_wrong("open", root, name);
        return r;
    }
    set_not_found();
    return nullptr;
}

void use_functions(StatFn stat, OpenFn open, bool verify, bool timing) {
    g_stat   = stat;
    g_open   = open;
    g_verify = verify;
    if (!g_index) g_index = new Index;
    if (timing && !g_opens) g_opens = new Opens;
}

void use_lists(bool on) noexcept { g_lists = on; }

void open_early(const wchar_t* list, int threads, bool read) {
    auto early     = std::make_unique<Early>();
    early->list    = list;
    early->threads = threads;
    early->warmup.prepare(FileList::read(early->list), early->opened, read);
    g_early = early.release();
    g_waiting.store(true);
}

uint32_t wrong_answers() noexcept { return g_wrong.load(); }

OptModuleResult init_opt_file_index(const MtContext& ctx) {
    OptModuleResult res{};
    res.name = "opt_file_index";
    const int mask = mts_env_int(L"MTS_OPT_FILE_INDEX_MASK", 0);
    if ((mask & 3) == 0) {
        std::snprintf(res.summary, sizeof(res.summary), "disabled (MTS_OPT_FILE_INDEX_MASK=0)");
        return res;
    }
    res.enabled = true;
    g_log       = ctx.log_fn;
    use_functions(nullptr, nullptr, mts_env_int(L"MTS_OPT_FILE_INDEX_VERIFY", 0) != 0, mts_env_int(L"MTS_OPT_FILE_INDEX_TIMING", 0) != 0);
    use_lists((mask & 1) != 0);
    const uintptr_t exe  = ctx.exe_base;
    const bool      stat = exe && mts_install_detour("FileIndex_stat", exe + kStat, reinterpret_cast<void*>(&stat_file), reinterpret_cast<void**>(&g_stat), kStatSig, sizeof(kStatSig));
    const bool      open = exe && mts_install_detour("FileIndex_open", exe + kOpen, reinterpret_cast<void*>(&open_file), reinterpret_cast<void**>(&g_open), kOpenSig, sizeof(kOpenSig));
    res.hooks_ok     = static_cast<uint32_t>(stat) + static_cast<uint32_t>(open);
    res.hooks_failed = 2u - res.hooks_ok;
    g_active = res.installed = res.hooks_ok > 0; // each of the two is useful alone
    if (open && (mask & 2)) {
        try {
            open_early(list_path(ctx.dll_module).c_str(), std::clamp(mts_env_int(L"MTS_OPT_FILE_INDEX_THREADS", 4), 1, 16), (mask & 4) != 0);
        } catch (...) { // no memory: the files are opened when the game needs them
        }
    }
    std::snprintf(res.summary, sizeof(res.summary), "%s stat=%d open=%d lists=%d early=%zu verify=%d", res.hooks_failed ? "INCOMPLETE" : "ACTIVE", stat, open, g_lists,
                  g_early ? g_early->warmup.numbers().listed : size_t{ 0 }, g_verify);
    return res;
}

void shutdown_opt_file_index(bool process_terminating) {
    (void)process_terminating; // The patches are taken back centrally by mts_uninstall_all_detours().
    if (!g_active) return;
    g_active = false;
    report();
    if (g_log) g_index->not_used([](const std::string& root) { g_log("FILEINDEX not used: %s", root.c_str()); });
}

void append_opt_file_index_json(char* buf, size_t buf_cap, size_t* pos) {
    const Sum s = sum();
    mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": true, \"active\": %s, \"missing\": %llu, \"asked\": %llu, \"wrong\": %u}", g_active ? "true" : "false",
                     static_cast<unsigned long long>(s.missing), static_cast<unsigned long long>(s.asked), g_wrong.load());
}

} // namespace mts::file_index
