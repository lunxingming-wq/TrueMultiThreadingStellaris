// Unit tests for load_lookup.h and opt_load_lookup.cpp with made-up lists and functions.
#include "opt_load_lookup.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

using namespace mts;
using namespace mts::load_lookup;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}

// A list of modifiers like the one of the game.
struct Modifiers {
    std::vector<uint8_t> bytes;
    List                 list{ nullptr, 0, 0 };

    void set(int32_t place, uint32_t key) {
        if (static_cast<size_t>(place) * FirstPlace::kEntry >= bytes.size()) bytes.resize((static_cast<size_t>(place) * 3 / 2 + 1) * FirstPlace::kEntry);
        uint8_t* const e = bytes.data() + static_cast<size_t>(place) * FirstPlace::kEntry;
        std::memcpy(e + FirstPlace::kKey, &key, sizeof(key));
        std::memcpy(e + FirstPlace::kKey + 4, &place, sizeof(place));
        list.entries = bytes.data();
        if (place >= list.count) list.count = place + 1;
    }
};

static void test_places() {
    std::mt19937 rng(7);
    FirstPlace   x;
    Modifiers    m;
    check(x.find(m.list, 5) == -1, "nothing in an empty list");
    int wrong = 0, found = 0;
    for (int step = 0; step < 200000; ++step) {
        const uint32_t key = rng() % 6000;
        switch (rng() % 64) {
        case 0: case 1: case 2: m.set(m.list.count, key); break; // the same key may come again
        case 3: if (m.list.count > 2 && rng() % 20 == 0) {
                    const auto place = static_cast<int32_t>(rng() % static_cast<uint32_t>(m.list.count));
                    x.written(place);
                    m.set(place, key);
                }
                break;
        case 4: if (rng() % 500 == 0) m.list.count = 0; break; // emptied
        default: {
            const int32_t i = x.find(m.list, key), right = FirstPlace::search(m.list, key);
            wrong += i != right;
            found += right >= 0;
        }
        }
        if (m.list.count == 0 && rng() % 2) { // filled again: the first entry is written again
            x.written(0);
            m.set(0, key);
        }
    }
    std::printf("  found=%d wrong=%d entries=%d\n", found, wrong, m.list.count);
    check(wrong == 0 && found > 10000, "200000 random steps: always the first place, like the search");

    for (int i = 0; i < 3000; ++i) m.set(m.list.count, 100000u + rng() % 9000);
    std::atomic<int> bad{ 0 };
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            std::mt19937 r(static_cast<unsigned>(t));
            for (int i = 0; i < 3000; ++i) {
                const uint32_t key = 100000u + r() % 9000;
                bad += x.find(m.list, key) != FirstPlace::search(m.list, key);
            }
        });
    }
    for (std::thread& t : threads) t.join();
    check(bad == 0, "four threads at once");
}

// The list of things to do, and what the functions of the game do with it.
struct Things {
    void*         functions = nullptr;
    List          list{ nullptr, 0, 0 };
    bool          wait = true;
    std::vector<uint8_t> bytes;

    uint8_t* self() { return reinterpret_cast<uint8_t*>(this); }
    void     show() {
        list.entries = bytes.data();
        list.count   = static_cast<int32_t>(bytes.size() / Owners::kEntry);
    }
    int of(const void* owner) const {
        int n = 0;
        for (size_t i = 0; i < bytes.size(); i += Owners::kEntry) n += Owners::owner_of(bytes.data() + i) == owner;
        return n;
    }
};
static_assert(offsetof(Things, list) == 8);
static Things g_things;
static int    g_removes = 0;
static void (*g_nested)() = nullptr; // what a thing to do does

static void __fastcall fake_remove(uint8_t* list, const void* owner) {
    auto& t = *reinterpret_cast<Things*>(list);
    ++g_removes;
    for (size_t i = t.bytes.size(); i; i -= Owners::kEntry) { // the last entry takes the free place
        uint8_t* const e = t.bytes.data() + i - Owners::kEntry;
        if (Owners::owner_of(e) != owner) continue;
        std::memmove(e, t.bytes.data() + t.bytes.size() - Owners::kEntry, Owners::kEntry);
        t.bytes.resize(t.bytes.size() - Owners::kEntry);
        t.show();
    }
}
static void* __fastcall fake_insert(uint8_t* list, int32_t, const uint8_t* entry) {
    auto& t = *reinterpret_cast<Things*>(list);
    if (t.wait) t.bytes.insert(t.bytes.end(), entry, entry + Owners::kEntry);
    else if (g_nested) g_nested();
    t.show();
    return t.bytes.data();
}
static const void* object(uint32_t n) { return reinterpret_cast<const void*>(uintptr_t{ 0x10000 } + 16u * n); }
static void add(uint32_t n) {
    uint8_t           entry[Owners::kEntry] = {};
    const void* const o = object(n);
    std::memcpy(entry + Owners::kOwner, &o, sizeof(o));
    insert_entry(g_things.self(), g_things.list.count, entry);
}
static void destroy(uint32_t n) { remove_owner(g_things.self(), object(n)); }

static void test_things() {
    use_list(g_things.self(), &fake_remove, &fake_insert, false);
    destroy(1);
    check(g_removes == 0, "nothing to remove from an empty list");
    add(1), add(2), add(2), add(3);
    destroy(4), destroy(5);
    check(g_removes == 0 && g_things.list.count == 4, "objects without an entry do not start a search");
    destroy(2);
    check(g_removes == 1 && g_things.list.count == 2 && g_things.of(object(2)) == 0, "entries are removed by the game");
    destroy(2);
    check(g_removes == 1, "and are gone after that");
    g_things.bytes.clear(), g_things.show(); // the end of loading
    add(1);
    destroy(1);
    check(g_things.list.count == 0, "found although the list was emptied by somebody else before");
    g_things.wait = false;
    g_nested = [] { g_things.wait = true, add(7), g_things.wait = false; };
    add(6);
    g_nested = nullptr;
    destroy(6);
    check(g_things.of(object(7)) == 1, "a thing that is done at once may add another one");
    destroy(7);
    check(g_things.list.count == 0, "which is found");
    g_things.wait = true;

    std::mt19937 rng(11);
    int          wrong = 0;
    for (int step = 0; step < 300000; ++step) {
        const uint32_t n = rng() % 3000;
        switch (rng() % 16) {
        case 0: case 1: add(n); break;
        case 2: if (rng() % 3000 == 0) g_things.bytes.clear(), g_things.show(); break;
        case 3: g_things.wait = rng() % 8 != 0; break;
        default:
            destroy(n % 2 ? n : n + 100000); // many objects never had an entry
            wrong += g_things.of(object(n % 2 ? n : n + 100000)) != 0;
        }
        if (g_things.bytes.size() > 400 * Owners::kEntry) g_things.bytes.clear(), g_things.show();
    }
    std::printf("  searches=%d of about 240000 wrong=%d\n", g_removes, wrong);
    check(wrong == 0, "300000 random steps: no entry of a destroyed object is left");
    check(g_removes < 60000, "and few searches");

    g_things.wait = true;
    use_list(g_things.self(), &fake_remove, &fake_insert, true);
    add(1), destroy(2), destroy(1);
    check(wrong_answers() == 0, "verify agrees");
    add(1), add(3);
    const void* const o = object(9);
    std::memcpy(g_things.bytes.data() + g_things.bytes.size() - Owners::kEntry + Owners::kOwner, &o, sizeof(o)); // behind our back
    destroy(9);
    check(wrong_answers() == 1 && g_things.of(o) == 0, "verify notices an entry it did not know and removes it");

    use_list(g_things.self(), &fake_remove, &fake_insert, false);
    add(20);
    std::thread([] { add(21); }).join();
    g_removes = 0;
    destroy(22), destroy(20), destroy(21);
    check(g_removes == 3 && g_things.of(object(20)) + g_things.of(object(21)) == 0, "a second thread: the game does all of it itself again");
    Things other;
    remove_owner(other.self(), object(1));
    check(g_removes == 4, "another list is left to the game");
}

// Places like those in the game. What is behind them tells which way was taken.
static void test_stubs() {
    uint8_t* const  mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    const uintptr_t at  = reinterpret_cast<uintptr_t>(mem);
    const uint8_t   name[] = {
        0x57, 0x48, 0x83, 0xec, 0x20, 0x33, 0xff, // push rdi; sub rsp, 20h; xor edi, edi
        0x4c, 0x63, 0x0d, 0xf2, 0x03, 0x00, 0x00, // movsxd r9, [mem + 400h]
        0x41, 0x8d, 0x81, 0x40, 0x42, 0x0f, 0x00, // lea eax, [r9 + 1000000]
        0xeb, 0x09,                               // jmp end
        0x8b, 0xc7, 0xeb, 0x05,                   // found (23): mov eax, edi; jmp end
        0xb8, 0xfe, 0xff, 0xff, 0xff,             // missing (27): mov eax, -2
        0x48, 0x83, 0xc4, 0x20, 0x5f, 0xc3,       // end: add rsp, 20h; pop rdi; ret
    };
    const uint8_t fresh[] = {
        0x53, 0x48, 0x83, 0xec, 0x20, 0x8b, 0xd9, // push rbx; sub rsp, 20h; mov ebx, ecx
        0x48, 0x63, 0x05, 0xf2, 0x02, 0x00, 0x00, // movsxd rax, [mem + 400h]
        0x05, 0x40, 0x42, 0x0f, 0x00, 0xeb, 0x0e, // add eax, 1000000; jmp end
        0x41, 0x8b, 0x80, 0x94, 0x00, 0x00, 0x00, 0xeb, 0x05, // found (21): mov eax, [r8 + 94h]; jmp end
        0x05, 0x80, 0x84, 0x1e, 0x00,             // missing (30): add eax, 2000000
        0x48, 0x83, 0xc4, 0x20, 0x5b, 0xc3,       // end: add rsp, 20h; pop rbx; ret
    };
    const uint8_t write[] = {
        0x41, 0x56, 0x57, 0x48, 0x83, 0xec, 0x28, 0x4c, 0x63, 0xf1, // push r14; push rdi; sub rsp, 28h; movsxd r14, ecx
        0x49, 0x69, 0xfe, 0xb0, 0x00, 0x00, 0x00, // imul rdi, r14, 0B0h
        0x48, 0x8b, 0xc7, 0x48, 0x83, 0xc4, 0x28, 0x5f, 0x41, 0x5e, 0xc3, // mov rax, rdi; add rsp, 28h; pop rdi; pop r14; ret
    };
    std::memcpy(mem, name, sizeof(name));
    std::memcpy(mem + 0x100, fresh, sizeof(fresh));
    std::memcpy(mem + 0x200, write, sizeof(write));
    static Modifiers m;
    for (int32_t i = 0; i < 1000; ++i) m.set(i, 3u * static_cast<uint32_t>(i % 900));
    std::memcpy(mem + 0x400, &m.list.count, 4);
    const auto ask_name  = reinterpret_cast<int(__fastcall*)(int, int, uint32_t)>(mem);
    const auto ask_new   = reinterpret_cast<int(__fastcall*)(uint32_t)>(mem + 0x100);
    const auto tell      = reinterpret_cast<int64_t(__fastcall*)(int32_t)>(mem + 0x200);
    check(ask_name(0, 0, 3) == 1001000 && ask_new(3) == 1001000 && tell(7) == 7 * 0xb0, "the made-up functions work");
    uint8_t       b1[7], b2[7], b3[7];
    const uint8_t other[7] = {};
    std::memcpy(b1, mem + 7, 7), std::memcpy(b2, mem + 0x107, 7), std::memcpy(b3, mem + 0x20a, 7);
    use_modifiers(&m.list, false);
    check(!install_name(at + 7, other, 1, 1) && !install_new(at + 0x107, other, 1, 1) && !install_write(at + 0x20a, other) && ask_name(0, 0, 3) == 1001000, "other code is left alone");
    check(install_write(at + 0x20a, b3) && install_name(at + 7, b1, at + 23, at + 27) && install_new(at + 0x107, b2, at + 0x100 + 21, at + 0x100 + 30), "installed");
    bool ok = true;
    for (uint32_t k = 0; k < 2800; ++k) {
        const int32_t i = FirstPlace::search(m.list, k);
        ok = ok && ask_name(0, 0, k) == (i < 0 ? -2 : i) && ask_new(k) == (i < 0 ? 2001000 : i);
    }
    check(ok, "both places get the place of the modifier or the way for a new one");
    m.set(1000, 4);
    check(ask_name(0, 0, 4) == 1000 && ask_new(4) == 1000 && ask_new(5) == 2001001, "an entry that was added is known");
    check(tell(500) == 500 * 0xb0, "writing an entry goes on as before");
    m.set(500, 7);
    check(ask_name(0, 0, 7) == 500 && ask_name(0, 0, 1500) == -2, "an entry that was written again is known");
    use_modifiers(&m.list, true);
    const uint32_t before = wrong_answers();
    check(ask_name(0, 0, 11) == -2, "(not there)");
    m.set(600, 11);
    check(ask_name(0, 0, 11) == 600 && wrong_answers() == before + 1, "verify notices an entry it was not told of and gives the right answer");
    mts_uninstall_all_detours();
    check(std::memcmp(mem, name, sizeof(name)) == 0 && std::memcmp(mem + 0x100, fresh, sizeof(fresh)) == 0 && std::memcmp(mem + 0x200, write, sizeof(write)) == 0, "taken back on unload");
    VirtualFree(mem, 0, MEM_RELEASE);
}

static void test_init() {
    MtContext ctx;
    SetEnvironmentVariableW(L"MTS_OPT_LOAD_LOOKUP_MASK", nullptr);
    auto r = init_opt_load_lookup(ctx);
    check(!r.enabled && !r.installed, "off by default");
    SetEnvironmentVariableW(L"MTS_OPT_LOAD_LOOKUP_MASK", L"3");
    r = init_opt_load_lookup(ctx);
    check(r.enabled && !r.installed && r.hooks_failed == 1u, "stays off without the game");
    void* const fake = VirtualAlloc(nullptr, 0x01d80000u, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    ctx.exe_base = reinterpret_cast<uintptr_t>(fake);
    r = init_opt_load_lookup(ctx);
    check(fake && !r.installed, "stays off when the game code differs");
    VirtualFree(fake, 0, MEM_RELEASE);
}

int main() {
    test_places();
    test_things();
    test_stubs();
    test_init();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
