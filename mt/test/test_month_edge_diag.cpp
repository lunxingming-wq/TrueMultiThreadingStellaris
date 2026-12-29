#include "config.h"
#include "hook.h"
#include "month_edge_diag.h"
#include "mt_module.h"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <thread>
#include <vector>
#include <windows.h>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::fprintf(stderr, "[FAIL] %s\n", msg);
    }
}

void clear_me_env() {
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG", nullptr);
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_HOOK_OUTERS", nullptr);
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_NODE", nullptr);
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_MIN_US", nullptr);
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_COLLECT_MIN", nullptr);
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_OUT", nullptr);
}

// ----------------------------------------------------------------------------
// 1. Explicit INI configuration parsing & defaults
// ----------------------------------------------------------------------------
void test_config_defaults_and_ini() {
    clear_me_env();

    auto d = mts::config_read_month_edge_diag();
    check(!d.enabled, "config default enabled == false");
    check(d.hook_outers, "config default hook_outers == true");
    check(!d.node_diag, "config default node_diag == false");
    check(d.min_us == 1000, "config default min_us == 1000");
    check(d.collect_min == 64, "config default collect_min == 64");
    check(d.out_path[0] == L'\0', "config default out_path empty");

    // Disabled master ignores sub-options
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_MIN_US", L"50");
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_NODE", L"1");
    d = mts::config_read_month_edge_diag();
    check(!d.enabled && d.min_us == 1000 && !d.node_diag, "disabled master leaves default min_us and node_diag=false");
    clear_me_env();

    const char* ini =
        "[month_edge]\n"
        "MTS_MONTH_EDGE_DIAG = 1\n"
        "MTS_MONTH_EDGE_DIAG_HOOK_OUTERS = 0\n"
        "MTS_MONTH_EDGE_DIAG_NODE = 1\n"
        "MTS_MONTH_EDGE_DIAG_MIN_US = -50\n"
        "MTS_MONTH_EDGE_DIAG_COLLECT_MIN = 99999999\n"
        "MTS_MONTH_EDGE_DIAG_OUT = \"C:\\temp\\me_test.bin\"\n";
    auto r = mts::config_apply_ini_buffer(ini, std::strlen(ini));
    check(r.keys_loaded == 6u, "INI loaded all 6 MTS_MONTH_EDGE_DIAG_* keys");

    d = mts::config_read_month_edge_diag();
    check(d.enabled, "INI enabled == true");
    check(!d.hook_outers, "INI hook_outers == false");
    check(d.node_diag, "INI node_diag == true");
    check(d.min_us == 0, "min_us clamped low to 0");
    check(d.collect_min == 1000000, "collect_min clamped high to 1000000");
    check(std::wcscmp(d.out_path, L"C:\\temp\\me_test.bin") == 0, "out_path parsed from quoted INI value");

    // Pre-existing env wins over INI
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_MIN_US", L"2500");
    const char* ini2 = "MTS_MONTH_EDGE_DIAG_MIN_US = 10\n";
    auto r2 = mts::config_apply_ini_buffer(ini2, std::strlen(ini2));
    check(r2.keys_skipped_env == 1u, "env-wins skips INI override");
    d = mts::config_read_month_edge_diag();
    check(d.min_us == 2500, "env value 2500 preserved");

    // Invalid numeric string falls back to default
    SetEnvironmentVariableW(L"MTS_MONTH_EDGE_DIAG_MIN_US", L"abc");
    d = mts::config_read_month_edge_diag();
    check(d.min_us == 1000, "invalid min_us falls back to 1000");

    clear_me_env();
}

// ----------------------------------------------------------------------------
// 2. Default-OFF zero-allocation / zero-callback guarantee
// ----------------------------------------------------------------------------
void test_disabled_zero_overhead() {
    clear_me_env();
    mts::MtContext ctx{};
    ctx.exe_base = 0;
    auto res = mts::init_month_edge_diag(ctx);
    check(!res.enabled && !res.installed && res.hooks_ok == 0u && res.hooks_failed == 0u,
          "init_month_edge_diag disabled when env unset");
    check(mts::mts_me_active_modnode_seq() == 0u, "active_modnode_seq == 0 when disabled");
    check(!mts::mts_me_collect_enabled(), "collect_enabled == false when disabled");
    check(!mts::mts_me_mark_dirty_enabled(), "mark_dirty_enabled == false when disabled");
    check(mts::mts_me_modnode_enter(nullptr, 0, 1) == 0u, "modnode_enter returns 0 when disabled");
    check(mts::mts_me_delayed_enter(0) == 0u, "delayed_enter returns 0 when disabled");

    char jbuf[512] = {};
    size_t jpos = 0;
    mts::append_month_edge_diag_json(jbuf, sizeof(jbuf), &jpos);
    check(std::strcmp(jbuf, "{\"enabled\": false}") == 0, "JSON reports disabled");
}

// ----------------------------------------------------------------------------
// 3. Prologue decode safety & zero RVA overlap for all 5 verified outer sites
// ----------------------------------------------------------------------------
void test_outer_signatures_and_rvas() {
    check(sizeof(mts::MonthEdgeFileHeader) == 64u, "MonthEdgeFileHeader == 64B");
    check(sizeof(mts::MonthEdgeRecord) == 64u, "MonthEdgeRecord == 64B");

    // Known already-hooked RVAs from opt_s4_daily / opt_s5_daily / opt_s8a_popmod_lazy
    const uint32_t existing[] = { 0x0033d380u, 0x003445b0u, 0x00ba0990u, 0x00740700u };

    for (size_t i = 0; i < mts::kMeOuterHookCount; ++i) {
        const auto& spec = mts::kMeOuterHookSpecs[i];
        // Zero overlap with other outer specs
        for (size_t j = i + 1; j < mts::kMeOuterHookCount; ++j) {
            check(spec.rva != mts::kMeOuterHookSpecs[j].rva, "outer hook RVAs distinct");
        }
        // Zero overlap with tapped already-hooked sites
        for (uint32_t e : existing) {
            check(spec.rva != e, "outer hook RVA does not collide with tapped sites");
        }
        // Verify stolen bytes (>= 5B) contain no short jump, no ret, no RIP-relative disp32
        size_t pos = 0;
        bool safe = true;
        while (pos < 5u && pos < sizeof(spec.expected_sig)) {
            auto d = mts::decode_x64_insn(spec.expected_sig + pos, sizeof(spec.expected_sig) - pos);
            if (!d.valid || d.is_short_br || d.is_ret || d.is_rip_rel || d.is_rel32_br) {
                safe = false;
                break;
            }
            pos += d.len;
        }
        check(safe && pos >= 5u && pos <= 12u, spec.name);
    }
}

// ----------------------------------------------------------------------------
// 4. Order-independent SplitMix64 key-set fingerprint
// ----------------------------------------------------------------------------
void test_key_fingerprint_parity() {
    uint32_t a[8] = { 101u, 202u, 303u, 404u, 505u, 606u, 707u, 808u };
    uint32_t b[8] = { 808u, 303u, 606u, 101u, 707u, 202u, 505u, 404u };
    uint32_t c[8] = { 101u, 202u, 303u, 404u, 505u, 606u, 707u, 809u };

    auto fa = mts::me_hash_keys_unordered(a, 8);
    auto fb = mts::me_hash_keys_unordered(b, 8);
    auto fc = mts::me_hash_keys_unordered(c, 8);
    auto fe = mts::me_hash_keys_unordered(nullptr, 0);

    check(fa.xor64 == fb.xor64 && fa.sum64 == fb.sum64, "permuted dirty set yields identical fingerprint");
    check(fa.xor64 != fc.xor64 || fa.sum64 != fc.sum64, "1-key difference yields distinct fingerprint");
    check(fe.xor64 == 0u && fe.sum64 == 0u, "empty key set yields zero fingerprint");

    // Duplicates are distinguished via sum64 even though xor64 cancels!
    uint32_t dup[2] = { 42u, 42u };
    auto fd = mts::me_hash_keys_unordered(dup, 2);
    check(fd.xor64 == 0u && fd.sum64 != 0u, "sum64 detects duplicate keys cancelled by xor64");
}

// ----------------------------------------------------------------------------
// 5. Lock-free bounded MPSC ring stress + overflow + binary file round-trip
// ----------------------------------------------------------------------------
void test_ring_mpsc_and_file_roundtrip() {
    mts::MonthEdgeRing ring;
    constexpr size_t kCap = 4096u;
    check(ring.init(kCap), "ring.init(4096)");

    constexpr int kThreads = 8;
    constexpr int kPerThread = 600; // 4800 > 4096 -> exercises overflow drop cleanly!
    std::vector<std::thread> workers;
    std::atomic<int> ok_total{0};

    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&, t]() {
            int ok = 0;
            for (int i = 0; i < kPerThread; ++i) {
                mts::MonthEdgeRecord r{};
                r.tid = static_cast<uint32_t>(t + 1);
                r.seq = static_cast<uint32_t>(i + 1);
                r.begin_qpc = static_cast<uint64_t>((t + 1) * 100000 + i);
                r.end_qpc   = r.begin_qpc + 42u;
                r.aux0      = r.begin_qpc ^ 0xA5A5A5A5ULL;
                r.kind      = static_cast<uint16_t>(mts::MeRecordKind::CollectDirty);
                if (ring.push(r)) ++ok;
            }
            ok_total.fetch_add(ok, std::memory_order_relaxed);
        });
    }
    for (auto& w : workers) w.join();

    check(ok_total.load() == static_cast<int>(kCap), "MPSC ring accepts exactly capacity records");
    check(ring.claimed_count() == kCap, "claimed_count == capacity");
    check(ring.dropped_count() == static_cast<uint64_t>(kThreads * kPerThread - kCap),
          "dropped_count == exact overflow count");

    std::vector<mts::MonthEdgeRecord> copied(kCap);
    const size_t n = ring.copy_committed(copied.data(), copied.size(), false);
    check(n == kCap, "copy_committed reads all 4096 records with zero gaps");
    bool no_tear = true;
    for (size_t i = 0; i < n; ++i) {
        const auto& r = copied[i];
        if (r.tid < 1u || r.tid > kThreads || r.seq < 1u || r.seq > kPerThread ||
            r.begin_qpc != static_cast<uint64_t>(r.tid * 100000u + (r.seq - 1u)) ||
            r.end_qpc != r.begin_qpc + 42u ||
            r.aux0 != (r.begin_qpc ^ 0xA5A5A5A5ULL)) {
            no_tear = false;
            break;
        }
    }
    check(no_tear, "zero torn records under 8-thread MPSC stress");

    // Binary file round-trip
    wchar_t tmp_dir[MAX_PATH] = {};
    DWORD dn = GetTempPathW(MAX_PATH, tmp_dir);
    check(dn > 0 && dn < MAX_PATH, "GetTempPathW ok");
    wchar_t bin_path[MAX_PATH] = {};
    std::swprintf(bin_path, MAX_PATH, L"%smts_me_test_%lu.bin", tmp_dir, GetCurrentProcessId());

    mts::MonthEdgeFileHeader hdr{};
    hdr.flags = 1u;
    hdr.qpc_freq = 10000000ULL;
    hdr.empty_tls_skips = 77u;
    hdr.empty_main_skips = 11u;
    hdr.exe_size_of_image = 0x03a68000u;
    hdr.min_us = 1000u;
    check(ring.write_binary_file(bin_path, hdr), "write_binary_file succeeded");

    HANDLE h = CreateFileW(bin_path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(h != INVALID_HANDLE_VALUE, "open written bin file");
    if (h != INVALID_HANDLE_VALUE) {
        mts::MonthEdgeFileHeader rh{};
        DWORD br = 0;
        check(ReadFile(h, &rh, sizeof(rh), &br, nullptr) && br == sizeof(rh), "read header 64B");
        check(rh.magic == mts::kMeMagic && rh.version == mts::kMeSchemaVersion && rh.record_size == 64u, "header magic/ver/size valid");
        check(rh.record_count == kCap && rh.dropped_count == static_cast<uint64_t>(kThreads * kPerThread - kCap), "header counts valid");
        check(rh.empty_tls_skips == 77u && rh.empty_main_skips == 11u, "header empty skip totals valid");
        mts::MonthEdgeRecord r0{};
        check(ReadFile(h, &r0, sizeof(r0), &br, nullptr) && br == sizeof(r0), "read first record 64B");
        check(r0.begin_qpc == copied[0].begin_qpc && r0.aux0 == copied[0].aux0, "round-trip record matches");
        CloseHandle(h);
    }
    DeleteFileW(bin_path);
}

// ----------------------------------------------------------------------------
// 6. Sub-phase attribution: repeated ModNodeUpdate + workers + DelayedEvents
// ----------------------------------------------------------------------------
void test_modnode_and_worker_attribution() {
    uint8_t fake_mgr[0xA00] = {};
    fake_mgr[mts::month_edge_rva::kModMgrTrackDirtyOff] = 1u;
    fake_mgr[mts::month_edge_rva::kModMgrFlushGuardOff] = 0u;

    const uintptr_t fake_base = 0x10000000ULL;
    const uint32_t  fake_size = 0x04000000u;

    mts::MeTestConfig tcfg{};
    tcfg.exe_base      = fake_base;
    tcfg.exe_size      = fake_size;
    tcfg.ring_capacity = 256u;
    tcfg.min_us        = 0;
    tcfg.collect_min   = 1;
    check(mts::month_edge_diag_test_init(tcfg), "test_init ok");

    // Simulate DelayedEvents containing ModNodeUpdate #1 (with 2 worker threads doing CollectDirty + PopMod)
    const uint64_t dtok = mts::mts_me_delayed_enter(fake_base + 0x00123456u);
    check(dtok != 0u, "delayed_enter active");

    const uint32_t seq1 = mts::mts_me_modnode_enter(fake_mgr, fake_base + 0x00BA0ABC, 10u);
    check(seq1 != 0u && mts::mts_me_active_modnode_seq() == seq1, "modnode_enter sets active seq1");

    uint32_t keys1[3] = { 11u, 22u, 33u };
    auto fp1 = mts::me_hash_keys_unordered(keys1, 3);
    std::thread w1([&]() {
        mts::mts_me_note_empty_skip(false);
        mts::mts_me_record_collect_dirty(mts::mts_me_active_modnode_seq(), 24u, 3u, 3u, fp1.xor64, fp1.sum64, fake_base + 0x025342B0u, 100u, 200u);
        mts::mts_me_record_popmod(mts::mts_me_active_modnode_seq(), 1000u, 1500u, 1u);
        mts::mts_me_record_popmod(mts::mts_me_active_modnode_seq(), 2000u, 2300u, 0u);
    });
    w1.join();

    fake_mgr[mts::month_edge_rva::kModMgrFlushGuardOff] = 1u;
    mts::mts_me_modnode_exit(seq1, fake_mgr, 11u);
    check(mts::mts_me_active_modnode_seq() == 0u, "modnode_exit clears active seq");
    mts::mts_me_delayed_exit(dtok);

    // Repeated ModNodeUpdate #2 in same frame with identical keys in different order
    const uint32_t seq2 = mts::mts_me_modnode_enter(fake_mgr, fake_base + 0x00545100, 11u);
    uint32_t keys2[3] = { 33u, 11u, 22u };
    auto fp2 = mts::me_hash_keys_unordered(keys2, 3);
    mts::mts_me_record_collect_dirty(seq2, 24u, 3u, 3u, fp2.xor64, fp2.sum64, fake_base + 0x025342B0u, 300u, 400u);
    mts::mts_me_modnode_exit(seq2, fake_mgr, 12u);

    // Repeated ModNodeUpdate #3 with a DIFFERENT dirty set
    const uint32_t seq3 = mts::mts_me_modnode_enter(fake_mgr, fake_base + 0x00545200, 12u);
    uint32_t keys3[3] = { 11u, 22u, 99u };
    auto fp3 = mts::me_hash_keys_unordered(keys3, 3);
    mts::mts_me_record_collect_dirty(seq3, 24u, 3u, 3u, fp3.xor64, fp3.sum64, fake_base + 0x025342B0u, 500u, 600u);
    mts::mts_me_modnode_exit(seq3, fake_mgr, 13u);

    mts::mts_me_note_empty_skip(true);

    mts::MonthEdgeRecord recs[32] = {};
    const size_t n = mts::month_edge_diag_test_copy_records(recs, 32);
    check(n == 8u, "expected 8 records (3 CollectDirty + 1 PopModSummary + 3 ModNodeUpdate + 1 DelayedEvents)");

    int c_mod = 0, c_col = 0, c_pop = 0, c_del = 0;
    uint64_t fp_seq1 = 0, fp_seq2 = 0, fp_seq3 = 0;
    for (size_t i = 0; i < n; ++i) {
        const auto& r = recs[i];
        if (r.kind == static_cast<uint16_t>(mts::MeRecordKind::CollectDirty)) {
            ++c_col;
            check(r.rva == 0x025342B0u, "CollectDirty first_vtable_rva converted correctly");
            check(r.meta == 24u, "CollectDirty type_idx == 24");
            if (r.seq == seq1) fp_seq1 = r.aux0;
            if (r.seq == seq2) fp_seq2 = r.aux0;
            if (r.seq == seq3) fp_seq3 = r.aux0;
        } else if (r.kind == static_cast<uint16_t>(mts::MeRecordKind::PopModSummary)) {
            ++c_pop;
            check(r.seq == seq1 && r.count_a == 2u && r.count_b == 1u && r.aux0 == 800u,
                  "PopModSummary aggregated 2 calls (1 elided, 800 qpc) for seq1 only");
        } else if (r.kind == static_cast<uint16_t>(mts::MeRecordKind::ModNodeUpdate)) {
            ++c_mod;
            if (r.seq == seq1) {
                check((r.meta & mts::kMeStageMaskDelayedEvents) != 0u, "seq1 tagged with DelayedEvents enclosing mask");
                check(((r.meta >> 16) & 0xFu) == 0xBu, "seq1 packed 988=1->1, 989=0->1 correctly (0b1011)");
                check(r.reserved == 3u, "seq1 total_collected == 3");
                check((r.aux0 & 0xFFFFFFFFULL) == 2u && (r.aux0 >> 32) == 1u && r.aux1 == 800u,
                      "seq1 ModNodeUpdate embeds popmod totals");
                check(r.rva == 0x00BA0ABCu, "seq1 caller_rva preserved");
            } else if (r.seq == seq2) {
                check((r.meta & mts::kMeStageMaskDelayedEvents) == 0u, "seq2 has no DelayedEvents enclosing mask");
                check(r.aux0 == 0u && r.aux1 == 0u, "seq2 has no stale popmod bleed from seq1");
            }
        } else if (r.kind == static_cast<uint16_t>(mts::MeRecordKind::DelayedEvents)) {
            ++c_del;
            check(r.count_a == 1u && r.rva == 0x00123456u, "DelayedEvents attributed 1 nested ModNodeUpdate");
        }
    }
    check(c_mod == 3 && c_col == 3 && c_pop == 1 && c_del == 1, "record kind counts match");
    check(fp_seq1 == fp_seq2 && fp_seq1 != fp_seq3, "repeated calls matched seq1==seq2 and distinguished seq3");

    const auto st = mts::get_month_edge_diag_stats();
    check(st.empty_tls_skips == 1u && st.empty_main_skips == 1u, "per-thread empty skips summed accurately");

    mts::month_edge_diag_test_shutdown();
}

// ----------------------------------------------------------------------------
// 7. Win64 ABI preservation test through real hook_install_timing + me_thunk
// ----------------------------------------------------------------------------
__declspec(noinline)
double abi_target_fn(
    uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
    uint64_t a5, uint64_t a6, double d1, double d2, int depth)
{
    volatile uint64_t sink = a1 + a2 + a3 + a4 + a5 + a6;
    if (depth > 0) {
        return abi_target_fn(a1, a2, a3, a4, a5, a6, d1, d2, depth - 1) + 1.25;
    }
    return static_cast<double>(sink) + d1 * 2.0 + d2 * 3.0;
}

void test_win64_abi_thunk_and_recursion() {
    check(mts::hook_engine_init(reinterpret_cast<uintptr_t>(&abi_target_fn)), "hook_engine_init ok");

    uint8_t sig[12] = {};
    std::memcpy(sig, reinterpret_cast<const void*>(&abi_target_fn), sizeof(sig));

    mts::MeTestConfig tcfg{};
    tcfg.exe_base      = reinterpret_cast<uintptr_t>(&abi_target_fn) - 0x1000ULL;
    tcfg.exe_size      = 0x01000000u;
    tcfg.ring_capacity = 64u;
    tcfg.min_us        = 0;
    tcfg.collect_min   = 0;
    check(mts::month_edge_diag_test_init(tcfg), "test_init for ABI test ok");

    mts::HookStatus st = mts::HookStatus::InvalidArg;
    bool hooked = mts::month_edge_diag_test_install_outer_hook(
        4u,
        reinterpret_cast<uintptr_t>(&abi_target_fn),
        mts::MeStageId::CountryDaily7c2070,
        sig, sizeof(sig), &st);
    check(hooked && st == mts::HookStatus::Ok, "hook_install_timing on abi_target_fn ok");

    if (hooked) {
        // Test recursive call + stack args (a5, a6) + XMM args/return!
        const double got = abi_target_fn(1, 2, 4, 8, 16, 32, 0.5, 1.5, 2);
        const double expect = static_cast<double>(1 + 2 + 4 + 8 + 16 + 32) + 0.5 * 2.0 + 1.5 * 3.0 + 2.5;
        check(std::fabs(got - expect) < 1e-12, "Win64 ABI preserved 6 int args + 2 double args + double ret across recursion");

        mts::MonthEdgeRecord recs[8] = {};
        const size_t n = mts::month_edge_diag_test_copy_records(recs, 8);
        check(n == 3u, "recursive hook emitted 3 OuterStage records");
        if (n == 3u) {
            // Innermost exits first (depth 3), outermost exits last (depth 1)
            check(recs[0].reserved == 3u && recs[1].reserved == 2u && recs[2].reserved == 1u,
                  "recursive stage depth tracked accurately (3 -> 2 -> 1)");
            check((recs[0].meta & mts::kMeStageMaskCountry7c2070) != 0u &&
                  (recs[2].meta & mts::kMeStageMaskCountry7c2070) == 0u,
                  "enclosing_stage_mask stays set during recursion and clears on outermost");
        }
    }

    mts::month_edge_diag_test_shutdown();
}

// ----------------------------------------------------------------------------
// 8. MEDG v2 A2 pure payload hash helper
// ----------------------------------------------------------------------------
void test_payload_hash_helper() {
    uint8_t mod[0x80] = {};
    int32_t ids_a[3]  = { 10, 20, 30 };
    int32_t ids_b[3]  = { 10, 30, 20 };
    int32_t ids_c[3]  = { 10, 20, 31 };
    uint8_t vals_a[32] = {};
    uint8_t vals_b[32] = {};
    vals_a[0] = 1; vals_a[16] = 7;
    vals_b[0] = 1; vals_b[16] = 8;

    auto set_mod = [&](const int32_t* ids, int32_t ni, const uint8_t* vals, int32_t nv) {
        std::memcpy(mod + mts::month_edge_rva::kModIdsDataOff, &ids, sizeof(ids));
        std::memcpy(mod + mts::month_edge_rva::kModIdsSizeOff, &ni, sizeof(ni));
        std::memcpy(mod + mts::month_edge_rva::kModValsDataOff, &vals, sizeof(vals));
        std::memcpy(mod + mts::month_edge_rva::kModValsSizeOff, &nv, sizeof(nv));
    };

    set_mod(nullptr, 0, nullptr, 0);
    const auto h_empty1 = mts::me_hash_modifier_payload(mod);
    const auto h_empty2 = mts::me_hash_modifier_payload(mod);
    check(h_empty1.valid && mts::me_payload_equal(h_empty1, h_empty2), "empty payload hashes equal");

    set_mod(ids_a, 3, vals_a, 2);
    const auto h_a1 = mts::me_hash_modifier_payload(mod);
    const auto h_a2 = mts::me_hash_modifier_payload(mod);
    check(h_a1.valid && mts::me_payload_equal(h_a1, h_a2), "identical payload hashes equal");
    check(!mts::me_payload_equal(h_empty1, h_a1), "empty != non-empty payload");

    set_mod(ids_b, 3, vals_a, 2);
    check(!mts::me_payload_equal(h_a1, mts::me_hash_modifier_payload(mod)), "payload hash is order-sensitive on ids");

    set_mod(ids_c, 3, vals_a, 2);
    check(!mts::me_payload_equal(h_a1, mts::me_hash_modifier_payload(mod)), "payload hash catches 1-bit id flip");

    set_mod(ids_a, 3, vals_b, 2);
    check(!mts::me_payload_equal(h_a1, mts::me_hash_modifier_payload(mod)), "payload hash catches 1-bit val flip");

    set_mod(ids_a, 2, vals_a, 2);
    check(!mts::me_payload_equal(h_a1, mts::me_hash_modifier_payload(mod)), "payload hash catches size change");

    set_mod(ids_a, mts::month_edge_rva::kMaxPayloadElems + 1, vals_a, 0);
    check(!mts::me_hash_modifier_payload(mod).valid, "oversize ids marked invalid");
    set_mod(ids_a, -1, vals_a, 0);
    check(!mts::me_hash_modifier_payload(mod).valid, "negative ids marked invalid");
    set_mod(nullptr, 1, nullptr, 0);
    check(!mts::me_hash_modifier_payload(mod).valid, "null data with nonzero size marked invalid");
}

// ----------------------------------------------------------------------------
// 9. MEDG v2 A1 (MarkDirtyRoot), A2 (NodeClassSummary), Plan A signatures
// ----------------------------------------------------------------------------
struct FakeNodeState {
    uint8_t  bytes[0x168];
    int32_t  ids[4];
    uint8_t  vals[64];
    int32_t  new_ids[4];
    uint8_t  new_vals[64];
    int32_t  new_n_ids;
    int32_t  new_n_vals;
    uint32_t rebuild_calls;
};

static FakeNodeState* g_fake_cur = nullptr;
void __fastcall fake_ensure_updated(void* node_ptr) {
    auto* const node = static_cast<uint8_t*>(node_ptr);
    if (*reinterpret_cast<int32_t*>(node + 0x08u) == -1) return;
    if (*reinterpret_cast<uint8_t*>(node + 0x108u) == 0u) return;
    auto* const srw = reinterpret_cast<SRWLOCK*>(node + 0x110u);
    AcquireSRWLockExclusive(srw);
    if (*reinterpret_cast<uint8_t*>(node + 0x108u) != 0u) {
        if (g_fake_cur && node == g_fake_cur->bytes) {
            std::memcpy(g_fake_cur->ids, g_fake_cur->new_ids, sizeof(g_fake_cur->ids));
            std::memcpy(g_fake_cur->vals, g_fake_cur->new_vals, sizeof(g_fake_cur->vals));
            *reinterpret_cast<int32_t*>(node + 0x50u + 0x1cu) = g_fake_cur->new_n_ids;
            *reinterpret_cast<int32_t*>(node + 0x50u + 0x44u) = g_fake_cur->new_n_vals;
            ++g_fake_cur->rebuild_calls;
        }
        *reinterpret_cast<uint8_t*>(node + 0x108u) = 0u;
    }
    ReleaseSRWLockExclusive(srw);
}

uint8_t __fastcall fake_3d7be0(void* a, void* b, void* c) {
    return static_cast<uint8_t>(((reinterpret_cast<uintptr_t>(a) ^ reinterpret_cast<uintptr_t>(b)) +
                                 reinterpret_cast<uintptr_t>(c)) & 0x1u);
}

__declspec(noinline) uint64_t fake_sub_7b73b0(uint64_t x, int depth) {
    volatile uint64_t s = x + 3u;
    if (depth > 0) return fake_sub_7b73b0(s, depth - 1) + 1u;
    return s;
}

__declspec(noinline) uint64_t fake_outer_7c2070(uint64_t x) {
    uint64_t r = fake_sub_7b73b0(x, 1);
    uint8_t c1 = mts::month_edge_diag_test_call_count_3d7be0(reinterpret_cast<void*>(1), reinterpret_cast<void*>(2), nullptr);
    uint8_t c2 = mts::month_edge_diag_test_call_count_3d7be0(reinterpret_cast<void*>(3), reinterpret_cast<void*>(2), nullptr);
    return r + c1 + c2;
}

void test_medg_v2_plan_a() {
    // Verify Plan A raw detour SIG12s + stolen bytes + zero overlaps with all known RVAs
    const uint32_t known_existing[] = {
        0x0033d380u, 0x003445b0u, 0x00ba0990u, 0x00740700u, 0x002d4040u, 0x002d2d30u
    };
    const uint32_t plan_a_raw_rvas[] = {
        mts::month_edge_rva::kNodeEnsureUpdated,
        mts::month_edge_rva::kCount3d7be0,
        mts::month_edge_rva::kVt2_t_08,
        mts::month_edge_rva::kVt2_t31_t23,
        mts::month_edge_rva::kVt2_t_20,
        mts::month_edge_rva::kVt2_t_30,
        mts::month_edge_rva::kVt2_t32
    };
    const uint8_t* plan_a_raw_sigs[] = {
        mts::kMeSigNodeEnsureUpdated,
        mts::kMeSigCount3d7be0,
        mts::kMeSigVt2_t_08,
        mts::kMeSigVt2_t31_t23,
        mts::kMeSigVt2_t_20,
        mts::kMeSigVt2_t_30,
        mts::kMeSigVt2_t32
    };
    for (size_t i = 0; i < 7; ++i) {
        for (size_t j = i + 1; j < 7; ++j) {
            check(plan_a_raw_rvas[i] != plan_a_raw_rvas[j], "Plan A raw RVAs distinct");
        }
        size_t stolen = 0;
        bool safe = true;
        while (stolen < 5u && stolen < 12u) {
            auto d = mts::decode_x64_insn(plan_a_raw_sigs[i] + stolen, 12u - stolen);
            if (!d.valid || d.is_short_br || d.is_ret || d.is_rip_rel || d.is_rel32_br) {
                safe = false;
                break;
            }
            stolen += d.len;
        }
        check(safe && stolen >= 5u && stolen <= 12u, "Plan A raw detour prologue decodes safely");
        if (i >= 2) check(stolen == 7u, "vt[2] thunk stolen length == 7B");
        for (uint32_t ex : known_existing) {
            check(plan_a_raw_rvas[i] != ex, "Plan A raw RVA has zero overlap with existing detours");
        }
        for (size_t j = 0; j < mts::kMeOuterHookCount; ++j) {
            check(plan_a_raw_rvas[i] != mts::kMeOuterHookSpecs[j].rva, "Plan A raw RVA != outer/inner timing RVAs");
        }
    }

    // Synthetic exe image for RVA resolution
    const uintptr_t fake_base = reinterpret_cast<uintptr_t>(&fake_outer_7c2070) - 0x40000ULL;
    mts::MeTestConfig tcfg{};
    tcfg.exe_base      = fake_base;
    tcfg.exe_size      = 0x02000000u;
    tcfg.ring_capacity = 128u;
    tcfg.min_us        = 0;
    tcfg.collect_min   = 0;
    tcfg.node_diag     = true;
    check(mts::month_edge_diag_test_init(tcfg), "test_init v2 node_diag ok");
    check(mts::mts_me_mark_dirty_enabled(), "mark_dirty callback active when node_diag=true");

    // A1: MarkDirtyRoot — first S5D6 (propagated) + first direct root + suppression + next epoch
    uint8_t mgr[0xA00] = {};
    uint8_t node_a[0x168] = {};
    uintptr_t fake_owner_vt = fake_base + 0x11110u;
    uintptr_t fake_node_vt  = fake_base + 0x22220u;
    uintptr_t fake_mod_vt   = fake_base + 0x33330u;
    void* fake_owner_ptr = &fake_owner_vt;
    std::memcpy(node_a + 0x00u, &fake_node_vt, sizeof(fake_node_vt));
    std::memcpy(node_a + 0x48u, &fake_owner_ptr, sizeof(fake_owner_ptr));
    std::memcpy(node_a + 0x50u, &fake_mod_vt, sizeof(fake_mod_vt));

    // Propagated call from 0x002d2e97 with mgr[0x941] == 0
    mts::mts_me_mark_dirty(mgr, node_a, fake_base + mts::month_edge_rva::kMarkDirtyChildrenRetRva, 77u, 32u, 0xAu);
    // Simulate mgr[0x941] set, then direct root call
    mgr[mts::month_edge_rva::kModMgrDirtyFlagOff] = 1u;
    mts::mts_me_mark_dirty(mgr, node_a, fake_base + 0x55550u, 88u, 24u, 0xBu);
    // Second direct call in same epoch must be suppressed
    mts::mts_me_mark_dirty(mgr, node_a, fake_base + 0x66660u, 99u, 17u, 0xCu);

    // A2: EnsureUpdated unchanged, changed, empty-both, clean skip, overflow bucket
    mts::month_edge_diag_test_set_orig_ensure(&fake_ensure_updated);
    const uint32_t seq = mts::mts_me_modnode_enter(mgr, fake_base + 0x440a64u, 1u);
    check(seq != 0u, "v2 modnode_enter ok");

    FakeNodeState fns{};
    g_fake_cur = &fns;
    InitializeSRWLock(reinterpret_cast<SRWLOCK*>(fns.bytes + 0x110u));
    std::memcpy(fns.bytes + 0x00u, &fake_node_vt, sizeof(fake_node_vt));
    std::memcpy(fns.bytes + 0x48u, &fake_owner_ptr, sizeof(fake_owner_ptr));
    int32_t id1 = 10;
    void* ids_p = fns.ids;
    void* vals_p = fns.vals;
    std::memcpy(fns.bytes + 0x08u, &id1, sizeof(id1));
    std::memcpy(fns.bytes + 0x50u + 0x10u, &ids_p, sizeof(ids_p));
    std::memcpy(fns.bytes + 0x50u + 0x38u, &vals_p, sizeof(vals_p));

    // Call 1: unchanged (1 id, 1 val -> identical)
    fns.ids[0] = 42; fns.new_ids[0] = 42;
    fns.vals[0] = 9; fns.new_vals[0] = 9;
    fns.new_n_ids = 1; fns.new_n_vals = 1;
    *reinterpret_cast<int32_t*>(fns.bytes + 0x50u + 0x1cu) = 1;
    *reinterpret_cast<int32_t*>(fns.bytes + 0x50u + 0x44u) = 1;
    fns.bytes[0x108u] = 1u;
    mts::month_edge_diag_test_call_ensure_updated(fns.bytes);

    // Call 2: changed (id 42 -> 43)
    fns.new_ids[0] = 43;
    fns.bytes[0x108u] = 1u;
    mts::month_edge_diag_test_call_ensure_updated(fns.bytes);

    // Call 3: empty -> empty
    fns.new_n_ids = 0; fns.new_n_vals = 0;
    *reinterpret_cast<int32_t*>(fns.bytes + 0x50u + 0x1cu) = 0;
    *reinterpret_cast<int32_t*>(fns.bytes + 0x50u + 0x44u) = 0;
    fns.bytes[0x108u] = 1u;
    mts::month_edge_diag_test_call_ensure_updated(fns.bytes);

    // Call 4: clean node skipped (rebuild_calls must remain 3)
    fns.bytes[0x108u] = 0u;
    mts::month_edge_diag_test_call_ensure_updated(fns.bytes);
    check(fns.rebuild_calls == 3u, "clean node did not trigger rebuild");

    // Overflow bucket: 16 extra distinct owner vtables -> slot 15 collects overflow
    uintptr_t extra_owners[16] = {};
    for (int i = 0; i < 16; ++i) {
        extra_owners[i] = fake_base + 0x80000u + static_cast<uintptr_t>(i) * 0x10u;
        void* p = &extra_owners[i];
        std::memcpy(fns.bytes + 0x48u, &p, sizeof(p));
        fns.bytes[0x108u] = 1u;
        mts::month_edge_diag_test_call_ensure_updated(fns.bytes);
    }
    g_fake_cur = nullptr;
    mts::mts_me_modnode_exit(seq, mgr, 2u);

    // After flush exit, epoch bumped so next S5D6 emits again with count_b == seq
    mts::mts_me_mark_dirty(mgr, node_a, fake_base + 0x77770u, 123u, 19u, 0xDu);

    // Inspect records emitted so far
    mts::MonthEdgeRecord recs[64] = {};
    const size_t n = mts::month_edge_diag_test_copy_records(recs, 64);
    size_t n_mark = 0, n_cls = 0;
    bool saw_first = false, saw_direct = false, saw_ovf = false, saw_post_epoch = false;
    bool saw_main_cls = false;
    for (size_t i = 0; i < n; ++i) {
        const auto& r = recs[i];
        if (r.kind == static_cast<uint16_t>(mts::MeRecordKind::MarkDirtyRoot)) {
            ++n_mark;
            const uint32_t owner_rva = static_cast<uint32_t>(r.aux0 & 0xFFFFFFFFu);
            const uint32_t mod_rva   = static_cast<uint32_t>(r.aux0 >> 32);
            const uint32_t node_rva  = static_cast<uint32_t>(r.aux1 & 0xFFFFFFFFu);
            if (r.count_a == 77u) {
                saw_first = (r.meta & mts::kMeMarkFlagFirstS5D6) != 0u &&
                            (r.meta & mts::kMeMarkFlagDirectRoot) == 0u &&
                            (r.meta & mts::kMeMarkFlag941AlreadySet) == 0u &&
                            owner_rva == 0x11110u && mod_rva == 0x33330u && node_rva == 0x22220u &&
                            (r.meta >> 16) == 32u;
            } else if (r.count_a == 88u) {
                saw_direct = (r.meta & mts::kMeMarkFlagDirectRoot) != 0u &&
                             (r.meta & mts::kMeMarkFlag941AlreadySet) != 0u &&
                             r.rva == 0x55550u && (r.meta >> 16) == 24u;
            } else if (r.count_a == 123u) {
                saw_post_epoch = (r.count_b == seq) &&
                                 (r.meta & mts::kMeMarkFlagFirstS5D6) != 0u &&
                                 (r.meta & mts::kMeMarkFlagDirectRoot) != 0u;
            }
        } else if (r.kind == static_cast<uint16_t>(mts::MeRecordKind::NodeClassSummary)) {
            ++n_cls;
            if (r.rva == 0x11110u && r.meta == 0x22220u) {
                saw_main_cls = (r.count_a == 3u && r.count_b == 2u && r.reserved == 1u);
            } else if (r.rva == 0xFFFFFFFFu) {
                saw_ovf = (r.count_a == 2u);
            }
        }
    }
    check(n_mark == 3u, "MarkDirtyRoot emitted 3 records (first, direct, post-epoch; dup suppressed)");
    check(saw_first, "first S5D6 recorded propagated flag941=0 and all 3 vt RVAs");
    check(saw_direct, "first direct root recorded flag941=1 and caller RVA");
    check(saw_post_epoch, "post-flush S5D6 bumped epoch and recorded count_b=last_modnode_seq");
    check(n_cls == mts::kMeNodeClassBuckets, "16 NodeClassSummary buckets emitted (15 exact + 1 overflow)");
    check(saw_main_cls, "main NodeClassSummary: calls=3 unchanged=2 empty_both=1");
    check(saw_ovf, "overflow bucket captured last 2 classes (0xFFFFFFFF)");

    // A3: SubStageSummary (recursive Inner7b73b0 + counter-only 0x003d7be0 inside CountryDaily7c2070)
    mts::month_edge_diag_test_set_orig_count_3d7be0(&fake_3d7be0);
    check(mts::hook_engine_init(reinterpret_cast<uintptr_t>(&fake_outer_7c2070)), "hook_engine_init for A3 ok");
    uint8_t sig_outer[12] = {}, sig_sub[12] = {};
    std::memcpy(sig_outer, reinterpret_cast<const void*>(&fake_outer_7c2070), 12);
    std::memcpy(sig_sub, reinterpret_cast<const void*>(&fake_sub_7b73b0), 12);
    mts::HookStatus st1 = mts::HookStatus::InvalidArg, st2 = mts::HookStatus::InvalidArg;
    bool h_out = mts::month_edge_diag_test_install_outer_hook(
        4u, reinterpret_cast<uintptr_t>(&fake_outer_7c2070), mts::MeStageId::CountryDaily7c2070, sig_outer, 12, &st1);
    bool h_sub = mts::month_edge_diag_test_install_outer_hook(
        5u, reinterpret_cast<uintptr_t>(&fake_sub_7b73b0), mts::MeStageId::Inner7b73b0, sig_sub, 12, &st2);
    check(h_out && h_sub, "A3 hooks installed on fake 7c2070 & 7b73b0");
    if (h_out && h_sub) {
        const uint64_t val = fake_outer_7c2070(10u);
        check(val == 19u, "A3 hooks preserve return values ((10+3)+3+1 + (1^2)&1 + (3^2)&1 = 19)");
        mts::MonthEdgeRecord recs2[96] = {};
        const size_t n2 = mts::month_edge_diag_test_copy_records(recs2, 96);
        bool saw_7b = false, saw_3d = false;
        for (size_t i = 0; i < n2; ++i) {
            if (recs2[i].kind == static_cast<uint16_t>(mts::MeRecordKind::SubStageSummary)) {
                if (recs2[i].rva == mts::month_edge_rva::kInner7b73b0) {
                    saw_7b = (recs2[i].aux1 == 2u && recs2[i].meta == 0u);
                } else if (recs2[i].rva == mts::month_edge_rva::kCount3d7be0) {
                    saw_3d = (recs2[i].aux1 == 2u && recs2[i].aux0 == 0u && recs2[i].meta == 1u);
                }
            }
        }
        check(saw_7b, "SubStageSummary captured recursive 0x007b73b0 calls=2 timed");
        check(saw_3d, "SubStageSummary captured counter-only 0x003d7be0 calls=2 meta=1");
    }

    // Verify MEDG v2 header version & JSON fields
    char jbuf[1024] = {};
    size_t jpos = 0;
    mts::append_month_edge_diag_json(jbuf, sizeof(jbuf), &jpos);
    check(std::strstr(jbuf, "\"node_diag_active\": true") != nullptr, "JSON reports node_diag_active=true");
    check(std::strstr(jbuf, "\"mark_dirty_roots\": 3") != nullptr, "JSON reports mark_dirty_roots=3");
    check(std::strstr(jbuf, "\"node_class_summaries\": 16") != nullptr, "JSON reports node_class_summaries=16");
    check(std::strstr(jbuf, "\"sub_stage_summaries\": 2") != nullptr, "JSON reports sub_stage_summaries=2");

    // Verify file header writes version == 2
    wchar_t tmp_dir[MAX_PATH] = {};
    GetTempPathW(static_cast<DWORD>(_countof(tmp_dir)), tmp_dir);
    wchar_t v2_path[MAX_PATH] = {};
    std::swprintf(v2_path, _countof(v2_path), L"%sme_v2_test_%lu.bin", tmp_dir, static_cast<unsigned long>(GetCurrentProcessId()));
    mts::month_edge_diag_test_shutdown();
    tcfg.node_diag = true;
    wcsncpy_s(tcfg.out_path, _countof(tcfg.out_path), v2_path, _TRUNCATE);
    check(mts::month_edge_diag_test_init(tcfg), "test_init v2 file roundtrip");
    check(mts::month_edge_diag_flush_now(), "v2 flush_now ok");
    HANDLE hf = CreateFileW(v2_path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        mts::MonthEdgeFileHeader hdr{};
        DWORD got = 0;
        BOOL ok = ReadFile(hf, &hdr, sizeof(hdr), &got, nullptr);
        CloseHandle(hf);
        check(ok && got == 64u && hdr.magic == mts::kMeMagic && hdr.version == 2u &&
              (hdr.flags & mts::kMeHdrFlagNodeDiag) != 0u,
              "MEDG v2 file header has version=2 and node_diag flag");
    } else {
        check(false, "failed to open flushed v2 file");
    }
    DeleteFileW(v2_path);
    mts::month_edge_diag_test_shutdown();
}

} // namespace

static void __fastcall fake_vt2_write(void* /*owner*/, void* node_ptr) {
    auto* const node = static_cast<uint8_t*>(node_ptr);
    if (g_fake_cur && node == g_fake_cur->bytes) {
        std::memcpy(g_fake_cur->ids, g_fake_cur->new_ids, sizeof(g_fake_cur->ids));
        std::memcpy(g_fake_cur->vals, g_fake_cur->new_vals, sizeof(g_fake_cur->vals));
        *reinterpret_cast<int32_t*>(node + 0x50u + 0x1cu) = g_fake_cur->new_n_ids;
        *reinterpret_cast<int32_t*>(node + 0x50u + 0x44u) = g_fake_cur->new_n_vals;
    }
}

void test_vt2_prev_flush_tracking() {
    const uintptr_t fake_base = reinterpret_cast<uintptr_t>(&fake_vt2_write) - 0x40000ULL;
    mts::MeTestConfig tcfg{};
    tcfg.exe_base      = fake_base;
    tcfg.exe_size      = 0x04000000u;
    tcfg.ring_capacity = 64u;
    tcfg.min_us        = 0;
    tcfg.collect_min   = 0;
    tcfg.node_diag     = true;
    check(mts::month_edge_diag_test_init(tcfg), "test_init vt2 ok");
    mts::month_edge_diag_test_set_orig_vt2_t32(&fake_vt2_write);
    mts::month_edge_diag_test_set_orig_vt2_t31_t23(&fake_vt2_write);

    uint8_t mgr[0xA00] = {};
    FakeNodeState fns{};
    g_fake_cur = &fns;
    void* ids_p = fns.ids;
    void* vals_p = fns.vals;
    std::memcpy(fns.bytes + 0x50u + 0x10u, &ids_p, sizeof(ids_p));
    std::memcpy(fns.bytes + 0x50u + 0x38u, &vals_p, sizeof(vals_p));
    uint8_t owner_t32[0x20] = {};
    uintptr_t vt32 = fake_base + 0x25c50a0u;
    uintptr_t fn32 = fake_base + 0x00de1230u;
    std::memcpy(owner_t32 + 0x00u, &vt32, sizeof(vt32));
    std::memcpy(owner_t32 + 0x10u, &fn32, sizeof(fn32));
    uint8_t owner_t31[0x20] = {};
    uintptr_t vt31 = fake_base + 0x2591490u;
    uintptr_t fn31 = fake_base + 0x008f1230u;
    std::memcpy(owner_t31 + 0x00u, &vt31, sizeof(vt31));
    std::memcpy(owner_t31 + 0x10u, &fn31, sizeof(fn31));

    // Flush 1: first_seen for t32 node (payload id=7)
    fns.new_ids[0] = 7; fns.new_n_ids = 1; fns.new_n_vals = 0;
    uint32_t s1 = mts::mts_me_modnode_enter(mgr, fake_base + 0x440a64u, 1u);
    mts::month_edge_diag_test_call_vt2_t32(owner_t32, fns.bytes);
    mts::mts_me_modnode_exit(s1, mgr, 2u);

    // Flush 2: identical payload id=7 -> unchanged_vs_prev == 1!
    uint32_t s2 = mts::mts_me_modnode_enter(mgr, fake_base + 0x440a64u, 2u);
    mts::month_edge_diag_test_call_vt2_t32(owner_t32, fns.bytes);
    mts::mts_me_modnode_exit(s2, mgr, 3u);

    // Flush 3: changed payload id=9 (t31 thunk on same node_ptr -> unchanged==0, first_seen==0)
    fns.new_ids[0] = 9;
    uint32_t s3 = mts::mts_me_modnode_enter(mgr, fake_base + 0x440a64u, 3u);
    mts::month_edge_diag_test_call_vt2_t31_t23(owner_t31, fns.bytes);
    mts::mts_me_modnode_exit(s3, mgr, 4u);

    g_fake_cur = nullptr;
    mts::MonthEdgeRecord recs[32] = {};
    const size_t n = mts::month_edge_diag_test_copy_records(recs, 32);
    bool ok1 = false, ok2 = false, ok3 = false;
    for (size_t i = 0; i < n; ++i) {
        const auto& r = recs[i];
        if (r.kind != static_cast<uint16_t>(mts::MeRecordKind::Vt2ClassSummary)) continue;
        if (r.seq == s1) ok1 = (r.rva == 0x25c50a0u && r.meta == 0x00de1230u && r.count_a == 1u && r.count_b == 0u && r.reserved == 1u);
        if (r.seq == s2) ok2 = (r.rva == 0x25c50a0u && r.meta == 0x00de1230u && r.count_a == 1u && r.count_b == 1u && r.reserved == 0u);
        if (r.seq == s3) ok3 = (r.rva == 0x2591490u && r.meta == 0x008f1230u && r.count_a == 1u && r.count_b == 0u && r.reserved == 0u);
    }
    check(ok1 && ok2 && ok3, "Vt2ClassSummary tracked first_seen -> unchanged_vs_prev -> changed with exact delegate RVA");
    check(mts::get_month_edge_diag_stats().vt2_class_summaries == 3u, "vt2_class_summaries stat == 3");
    mts::month_edge_diag_test_shutdown();
}

int main() {
    test_config_defaults_and_ini();
    test_disabled_zero_overhead();
    test_outer_signatures_and_rvas();
    test_key_fingerprint_parity();
    test_ring_mpsc_and_file_roundtrip();
    test_modnode_and_worker_attribution();
    test_win64_abi_thunk_and_recursion();
    test_payload_hash_helper();
    test_medg_v2_plan_a();
    test_vt2_prev_flush_tracking();

    std::printf("test_month_edge_diag: pass=%d fail=%d\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
