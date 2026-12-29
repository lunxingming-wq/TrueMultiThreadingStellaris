// Unit tests for file_index.h and opt_file_index.cpp with real files in a temporary folder.
#include "file_index.h"
#include "file_warmup.h"
#include "opt_file_index.h"

#include <cstdio>
#include <intrin.h>
#include <random>
#include <set>
#include <thread>
#include <tlhelp32.h>

using namespace mts;
using file_index::Answer;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

static std::string g_dir; // UTF-8 like all paths of the game, ends with a separator
static std::string dos(std::string s) {
    for (char& c : s) c = c == '/' ? '\\' : c;
    return s;
}
static std::wstring wide(const std::string& utf8) {
    std::wstring w(utf8.size(), L'\0');
    w.resize(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), static_cast<int>(w.size()))));
    return w;
}
static std::string narrow(const std::wstring& w) {
    std::string s(w.size() * 3, '\0');
    s.resize(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr)));
    return s;
}
static DWORD attributes(const std::string& path) { return GetFileAttributesW(wide(dos(path)).c_str()); }
static bool  exists(const std::string& root, const std::string& name) { return attributes(root + name) != INVALID_FILE_ATTRIBUTES; }
// Is one of the folders on the way to `name` a file?
static bool through_file(const std::string& root, const std::string& name) {
    for (size_t k = 0; (k = name.find_first_of("/\\", k)) != std::string::npos; ++k) {
        const DWORD a = attributes(root + name.substr(0, k));
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return true;
    }
    return false;
}
static void folder(const std::string& p) { CreateDirectoryW(wide(dos(g_dir + p)).c_str(), nullptr); }
static void file(const std::string& p) {
    const HANDLE h = CreateFileW(wide(dos(g_dir + p)).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h); // the random paths may lead through a file
}
static void remove_all(const std::wstring& p) {
    WIN32_FIND_DATAW d;
    const HANDLE     h = FindFirstFileW((p + L"*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring n = d.cFileName;
        if (n == L"." || n == L"..") continue;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_all(p + n + L"\\");
        else DeleteFileW((p + n).c_str());
    } while (FindNextFileW(h, &d));
    FindClose(h);
    RemoveDirectoryW(p.c_str());
}

static void test_plain() {
    using file_index::is_plain_path;
    bool ok = true;
    for (const char* s : { "a", "gfx/models/x.mesh", "common\\defines\\00.txt", "a b (1).dds", "console.txt", "auxiliary/nullify.txt", ".hidden", "comx1/y" }) ok = ok && is_plain_path(s);
    check(ok, "ordinary names are answered from lists");
    ok = true;
    for (const char* s : { "", "/a", "a/", "a//b", "../a", "a/./b", "a.", "a ", "a*", "a?b", "a:b", "PROGRA~1/x", "nul", "a/NUL.txt", "con", "com1", "LPT9.dds", "aux .txt", "conin$", "\xe4\xb8\xad", "a\tb" }) {
        if (is_plain_path(s)) std::printf("  plain: '%s'\n", s), ok = false;
    }
    check(ok, "names with a special meaning for Windows are not");
}

// The test environment gives the game its folder of mods as a path below the current folder.
static void test_current_folder() {
    file_index::Index x;
    wchar_t           before[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, before);
    SetCurrentDirectoryW(wide(g_dir + "user").c_str());
    const char* const root = "mod/local\\";
    check(x.look(root, "x.txt") == Answer::ask && x.look(root, "zzz.txt") == Answer::missing, "a root below the current folder");
    SetCurrentDirectoryW(before);
    check(x.look(root, "zzz.txt") == Answer::ask, "which is not used any more when the current folder changes");
    int n = 0;
    x.not_used([&](const std::string& s) { n += s == root; });
    check(n == 1, "and that can be seen in the log");
}

static void test_look() {
    file_index::Index x;
    const std::string mod = g_dir + "mod1\\";
    check(x.look(mod.c_str(), "gfx/ships/a.mesh") == Answer::ask && x.look(mod.c_str(), "GFX\\Ships\\A.MESH") == Answer::ask, "a file that is there: Windows is asked, in any case and with any separator");
    check(x.look(mod.c_str(), "gfx/ships/b.mesh") == Answer::missing && x.look(mod.c_str(), "nothing/ships/b.mesh") == Answer::missing, "a missing file and a missing folder");
    check(x.look(mod.c_str(), "gfx/ships/a.mesh/x") == Answer::ask && x.look(mod.c_str(), "nothing/../gfx") == Answer::ask, "strange paths are left to Windows");
    check(x.look((g_dir + "nowhere\\").c_str(), "a") == Answer::ask, "a folder that cannot be listed is left to Windows");
    check(x.look("\\mod1\\", "zzz") == Answer::ask && x.look("C:mod1\\", "zzz") == Answer::ask && x.look((g_dir + "mod1").c_str(), "zzz") == Answer::ask && x.look(nullptr, "zzz") == Answer::ask, "so are roots without a separator at the end or below the current folder of a drive");
    const auto t = x.totals();
    check(t.folders == 4 && t.incomplete == 1 && t.not_used == 3, "each folder is listed once");

    const std::string user = g_dir + "user\\";
    check(x.look(user.c_str(), "zzz.txt") == Answer::ask, "the folder with the saves is not used");
    check(x.look((user + "mod\\local\\").c_str(), "zzz.txt") == Answer::missing, "a mod inside of it is");
    x.written(mod.c_str());
    check(x.look(mod.c_str(), "gfx/ships/b.mesh") == Answer::ask, "nothing is answered any more once somebody writes there");

    char buffer[300];
    strcpy_s(buffer, (g_dir + "mod2\\").c_str());
    const bool first = x.look(buffer, "only2.txt") == Answer::ask && x.look(buffer, "only3.txt") == Answer::missing;
    strcpy_s(buffer, (g_dir + "mod3\\").c_str());
    check(first && x.look(buffer, "only2.txt") == Answer::missing && x.look(buffer, "only3.txt") == Answer::ask, "the same memory used for another folder is noticed");

    const std::string uni = g_dir + "\xe6\xa8\xa1\xe7\xbb\x84\\"; // two Chinese characters, UTF-8
    folder("\xe6\xa8\xa1\xe7\xbb\x84");
    file("\xe6\xa8\xa1\xe7\xbb\x84/\xe6\xa8\xa1.txt");
    file("\xe6\xa8\xa1\xe7\xbb\x84/here.txt");
    check(x.look(uni.c_str(), "here.txt") == Answer::ask && x.look(uni.c_str(), "gone.txt") == Answer::missing && x.look(uni.c_str(), "\xe6\xa8\xa1.txt") == Answer::ask, "folders and files with Chinese names");
}

// Random files, random questions, several threads: "missing" must always be what Windows says.
static void test_random() {
    static const char* const part[] = { "gfx", "Common", "a", "b.txt", "C.TXT", "data.dds", "x y", "0", "Ships", "events" };
    std::mt19937 rng(5);
    const auto   path = [&](std::mt19937& r) {
        std::string p = part[r() % 10];
        for (unsigned n = r() % 4; n; --n) p += (r() % 2 ? "/" : "\\") + std::string(part[r() % 10]);
        return p;
    };
    for (int m = 0; m < 8; ++m) {
        const std::string root = "r" + std::to_string(m) + "/";
        folder(root);
        for (int i = 0; i < 60; ++i) {
            const std::string p = path(rng);
            for (size_t k = 0; (k = p.find_first_of("/\\", k)) != std::string::npos; ++k) folder(root + p.substr(0, k));
            if (rng() % 4) {
                if (!exists(g_dir + root, p)) file(root + p);
            } else folder(root + p);
        }
    }
    file_index::Index        x;
    std::atomic<int>         wrong{ 0 }, needless{ 0 }, missing{ 0 }, there{ 0 };
    std::vector<std::thread> all;
    std::vector<std::string> roots;
    for (int m = 0; m < 8; ++m) roots.push_back(dos(g_dir + "r" + std::to_string(m) + "/"));
    for (int t = 0; t < 4; ++t) {
        all.emplace_back([&, t] {
            std::mt19937 r(100 + t);
            for (int i = 0; i < 6000; ++i) {
                const std::string& root = roots[r() % 8];
                const std::string  p    = path(r);
                const bool         is   = exists(root, p);
                if (x.look(root.c_str(), p.c_str()) == Answer::missing) ++missing, wrong += is ? 1 : 0;
                else if (is) ++there;
                else if (!through_file(root, p)) ++needless; // only a file used as a folder is left to Windows
            }
        });
    }
    for (auto& t : all) t.join();
    std::printf("  missing=%d there=%d wrong=%d needless=%d\n", missing.load(), there.load(), wrong.load(), needless.load());
    check(wrong == 0 && missing > 5000 && there > 2000, "24000 questions from four threads: never 'missing' when Windows finds it");
    check(needless == 0, "and Windows is not asked without need");
}

// Many threads ask for the same few folders at the same moment, again and again with nothing listed yet.
static void test_first_use() {
    std::atomic<int> wrong{ 0 };
    for (int round = 0; round < 60; ++round) {
        const auto               x = std::make_unique<file_index::Index>();
        std::atomic<int>         ready{ 0 };
        std::vector<std::thread> all;
        for (int t = 0; t < 8; ++t) {
            all.emplace_back([&, t] {
                char root[4][MAX_PATH]; // each thread has its own copies: the addresses are used again in the next round
                for (int m = 0; m < 4; ++m) strcpy_s(root[m], dos(g_dir + (m == 3 ? "user/" : "mod" + std::to_string(m + 1) + "/")).c_str());
                for (++ready; ready < 8;) YieldProcessor();
                for (int i = 0; i < 40; ++i) {
                    wrong += x->look(root[0], "gfx/ships/a.mesh") != Answer::ask;
                    wrong += x->look(root[0], "gfx/ships/b.mesh") != Answer::missing;
                    wrong += x->look(root[1 + (i + t) % 2], "gfx/ships/a.mesh") != Answer::missing;
                    wrong += x->look(root[3], "not there") != Answer::ask;
                }
            });
        }
        for (auto& t : all) t.join();
    }
    check(wrong == 0, "eight threads at once on folders that are not listed yet, 60 times");
}

// The error of the thread is kept in the first block of thread memory, like in the game.
thread_local char g_block[0x2000];
static uint32_t& last_error() { return *reinterpret_cast<uint32_t*>(*reinterpret_cast<char**>(__readgsqword(0x58)) + 0x350); }
static int       g_stats = 0, g_opens = 0;
static int __fastcall fake_stat(const char* root, const char* name, void*) { return ++g_stats, exists(root, name) ? 1 : 0; }
static void* __fastcall fake_open(const char* root, const char* name, int) { return ++g_opens, exists(root, name) ? &g_opens : nullptr; }

static void test_calls() {
    g_block[0] = 1;
    const auto* const at = reinterpret_cast<char*>(&last_error());
    check(at >= g_block && at < g_block + sizeof(g_block), "(the test has room for the error code)");
    file_index::use_functions(&fake_stat, &fake_open, false);
    const std::string mod = g_dir + "mod1\\";
    last_error() = 0;
    check(file_index::stat_file(mod.c_str(), "no.txt", nullptr) == 0 && last_error() == 0x0b && g_stats == 0, "missing: answered with the error 'not found' and without Windows");
    last_error() = 0;
    check(file_index::open_file(mod.c_str(), "no.txt", 'r') == nullptr && last_error() == 0x0b && g_opens == 0, "the same for opening");
    check(file_index::stat_file(mod.c_str(), "gfx", nullptr) == 1 && file_index::open_file(mod.c_str(), "gfx/ships/a.mesh", 'r') && g_stats == 1 && g_opens == 1, "what is there goes to the game's own function");
    file(std::string("mod1/new.txt"));
    check(file_index::stat_file(mod.c_str(), "new.txt", nullptr) == 0, "(a new file is not seen, as described)");
    file_index::use_functions(&fake_stat, &fake_open, true);
    check(file_index::stat_file(mod.c_str(), "new.txt", nullptr) == 1 && file_index::open_file(mod.c_str(), "new.txt", 'r') && file_index::wrong_answers() == 2, "verify notices that and gives the right answer");
    file_index::use_functions(&fake_stat, &fake_open, false);
    file_index::open_file(mod.c_str(), "other.txt", 'w');
    check(file_index::stat_file(mod.c_str(), "new.txt", nullptr) == 1, "after writing there Windows is asked again");
    file_index::use_functions(&fake_stat, &fake_open, false, true);
    g_opens = 0;
    const std::string two = g_dir + "mod2\\";
    check(file_index::open_file(two.c_str(), "only2.txt", 'r') && file_index::open_file(two.c_str(), "only2.txt", 'r') && !file_index::open_file(two.c_str(), "no.txt", 'r') &&
              g_opens == 2, "timing changes no answer");
}

// ---- file_warmup.h: opening the files of last time early

static const std::vector<std::wstring> kNone;
static std::wstring at(const char* name) { return wide(dos(g_dir + name)); }
static std::string  content(const std::wstring& path) {
    std::string  s(65536, '\0');
    DWORD        n = 0;
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    ReadFile(h, s.data(), static_cast<DWORD>(s.size()), &n, nullptr);
    CloseHandle(h);
    s.resize(n);
    return s;
}
static void write(const std::wstring& path, const std::string& s) {
    DWORD        n = 0;
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &n, nullptr);
    CloseHandle(h);
}

static void test_list() {
    using file_index::FileList;
    const std::wstring to = at("list.txt"), a = at("mod1/gfx/ships/a.mesh"), b = at("mod2/only2.txt"), c = at("mod3/only3.txt");
    FileList           l;
    check(l.add(b) && l.add(a) && !l.add(b) && l.size() == 2, "list: each file once");
    std::wstring other = b;
    for (wchar_t& x : other) x = x == L'\\' ? L'/' : x;
    other.replace(other.size() - 4, 4, L".TXT");
    check(l.has(other) && !l.add(other) && !l.has(c), "list: upper case and / make no difference");
    check(l.save(to, kNone) && FileList::read(to) == std::vector<std::wstring>{ b, a }, "list: comes back in the same order, with Chinese letters");
    check(GetFileAttributesW((to + L".new").c_str()) == INVALID_FILE_ATTRIBUTES, "list: no second file is left");
    check(l.save(to, { a, b, c }) && FileList::read(to).size() == 2, "list: a file that was not needed this time is forgotten");
    check(l.save(to, { c, a, b, at("x1"), at("x2"), at("x3"), at("x4"), at("x5") }) && FileList::read(to).size() == 8 && FileList::read(to)[2] == c, "list: kept behind the new ones after a short game");
    write(to, "# text\r\n\r\nC:\\one.txt\nrelative.txt\r\n\\\\server\\x.txt\r\nD:\\bad\xff\xfe.txt\r\nD:\\last.txt");
    check(FileList::read(to) == std::vector<std::wstring>{ L"C:\\one.txt", L"D:\\last.txt" }, "list: lines that are no full path on a drive are left out");
    check(FileList::read(at("nothing.txt")).empty(), "list: no list, no files");
    static HANDLE busy;
    busy = CreateFileW(to.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    std::thread later([] { Sleep(120); CloseHandle(busy); });
    check(l.save(to, kNone) && FileList::read(to).size() == 2, "list: waits a moment when another program reads the old one");
    later.join();
    check(!l.save(at("no folder/list.txt"), kNone), "list: a folder that is not there is no accident");
    DeleteFileW(to.c_str());
}

// Up to a minute: the threads have a low priority, and the other suites may keep all cores busy.
static bool until(bool (*done)()) {
    const ULONGLONG end = GetTickCount64() + 60000;
    while (!done() && GetTickCount64() < end) Sleep(5);
    return done();
}

static file_index::Warmup* g_warm = nullptr;
static void test_warmup() {
    using namespace file_index;
    const std::wstring a = at("mod1/gfx/ships/a.mesh"), b = at("mod2/only2.txt"), c = at("mod3/only3.txt");
    write(b, std::string(700000, 'x'));
    for (const bool read : { false, true }) {
        static FileList seen; // both live until the end, like in the game
        if (!seen.size()) seen.add(a);
        g_warm = new Warmup;
        g_warm->prepare({ a, b, at("mod2/gone.txt"), c }, seen, read);
        g_warm->start(3);
        const bool            done = until([] { return g_warm->numbers().ms != 0; });
        const Warmup::Numbers n    = g_warm->numbers();
        std::printf("  done=%d listed=%zu opened=%llu game_was_first=%llu gone=%llu ms=%u\n", done, n.listed, static_cast<unsigned long long>(n.opened),
                    static_cast<unsigned long long>(n.game_was_first), static_cast<unsigned long long>(n.gone), n.ms);
        check(done && n.listed == 4 && n.opened == 2 && n.game_was_first == 1 && n.gone == 1, read ? "early: opened and read" : "early: opened");
    }
    // The game asks for its files like this; another program may even delete them.
    const HANDLE h = CreateFileW(b.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    static FileList none;
    g_warm = new Warmup;
    g_warm->prepare({ b }, none, true);
    g_warm->start(1);
    check(until([] { return g_warm->numbers().ms != 0; }) && g_warm->numbers().opened == 1, "early: a file the game has open");
    CloseHandle(h);
    check(DeleteFileW(b.c_str()) != 0, "early: no file stays open");
    file("mod2/only2.txt");
}

static void test_quiet() {
    using namespace file_index;
    const std::wstring to = at("quiet.txt");
    FileList           l;
    check(save_when_quiet(l, kNone, to, 1, 2, 10, 1) == 0 && content(to).empty(), "quiet: nothing to save");
    l.add(at("mod1/gfx/ships/a.mesh"));
    check(save_when_quiet(l, kNone, to, 1, 2, 10, 2) == 0, "quiet: too few files");
    check(save_when_quiet(l, kNone, to, 1, 2, 10, 1) == 1 && FileList::read(to).size() == 1, "quiet: saved once when nothing is added");
    std::thread more([&] {
        for (int i = 0; i < 40; ++i) {
            l.add(at("mod1/") + std::to_wstring(i));
            Sleep(1);
        }
    });
    const int n = save_when_quiet(l, kNone, to, 10, 5, 100, 1);
    more.join();
    check(n >= 1 && FileList::read(to).size() == 41, "quiet: saved again when files were added");
    DeleteFileW(to.c_str());
}

// How many threads there are that were not there the last time.
static size_t new_threads() {
    static std::set<DWORD> known;
    size_t                 n = 0;
    const HANDLE           s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32          t{ sizeof(t) };
    for (BOOL more = Thread32First(s, &t); more; more = Thread32Next(s, &t)) {
        if (t.th32OwnerProcessID == GetCurrentProcessId()) n += known.insert(t.th32ThreadID).second;
    }
    CloseHandle(s);
    return n;
}

// Like in the game: open_file() with the names kept, then again with the list of the first time.
static void test_early_calls() {
    using namespace file_index;
    // not mod1: test_calls() has written there, and a folder may get the same place in memory
    const std::string  mod = g_dir + "mod3\\", user = g_dir + "user\\";
    const std::wstring list = at("early.txt");
    static int         asked;
    asked = 0;
    use_functions([](const char*, const char*, void*) { return 0; },
                  [](const char* root, const char* name, int) -> void* { ++asked; return exists(root, name) ? &asked : nullptr; }, false);
    FileList one;
    one.add(at("mod1/gfx/ships/a.mesh"));
    check(one.save(list, kNone), "calls: a list to begin with");
    // install-1227b: the game ended itself, because threads were started before it was ready.
    new_threads();
    open_early(list.c_str(), 2, false);
    check(new_threads() == 0, "calls: no thread before the first question");
    stat_file(mod.c_str(), "only3.txt", nullptr);
    check(new_threads() > 0, "calls: threads after the first question");
    check(open_file(mod.c_str(), "only3.txt", 'r') && !open_file(mod.c_str(), "no.txt", 'r') && asked == 1, "calls: the answers stay the same");
    check(open_file(user.c_str(), "mod/local/x.txt", 'r') != nullptr, "calls: file of the user");
    file("user/save games/\xe9\xbb\x84.sav");
    check(open_file(user.c_str(), "save games/\xe9\xbb\x84.sav", 'r') != nullptr, "calls: save with a Chinese name");
    std::wstring path;
    static Index* const other = new Index; // has not seen the folder yet
    check(!other->full_path(user.c_str(), "save games/\xe9\xbb\x84.sav", path), "calls: the folder of the user is never kept, also when it is the first question");
    check(other->full_path(mod.c_str(), "only3.txt", path) && path == at("mod3/only3.txt"), "calls: full path");
    use_lists(false);
    asked = 0;
    check(!open_file(mod.c_str(), "no.txt", 'r') && asked == 1, "calls: without lists the game is asked");
    use_lists(true);
}

int main() {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    // Chinese characters in every path, like on a computer whose user has a Chinese name
    g_dir = narrow(t) + "mts_file_index_\xe6\xb5\x8b\xe8\xaf\x95_" + std::to_string(GetCurrentProcessId()) + "\\";
    folder("");
    for (const char* p : { "mod1", "mod1/gfx", "mod1/gfx/ships", "mod2", "mod3", "user", "user/save games", "user/mod", "user/mod/local" }) folder(p);
    for (const char* p : { "mod1/gfx/ships/a.mesh", "mod2/only2.txt", "mod3/only3.txt", "user/mod/local/x.txt" }) file(p);
    test_plain();
    test_look();
    test_current_folder();
    test_random();
    test_first_use();
    test_calls();
    test_list();
    test_warmup();
    test_quiet();
    test_early_calls();
    remove_all(wide(g_dir));
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
