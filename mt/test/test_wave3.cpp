#include "opt_wave3.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace mts::wave3;

namespace {

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (cond) {                                                           \
            ++g_pass;                                                         \
        } else {                                                              \
            ++g_fail;                                                         \
            std::printf("FAIL line %d: %s\n", __LINE__, msg);                 \
        }                                                                     \
    } while (0)

struct FakeShipInfo {
    uint8_t  pad0[0x30]{};
    uint32_t flags30 = 0;
    uint8_t  pad34[0x12c - 0x34]{};
    uint32_t kind = 0;
};

static FakeShipInfo g_ship_info{};
static const void* __fastcall fake_vt10(void* /*self*/) {
    return &g_ship_info;
}
static uintptr_t g_fake_vtbl[4] = { 0, 0, reinterpret_cast<uintptr_t>(&fake_vt10), 0 };

struct FakeShip {
    uint8_t    pad0[0x518]{};
    uintptr_t* vtbl_518 = g_fake_vtbl;
    int64_t    top_writes[8]{};
    int32_t    bkt_idx = 0;
    int32_t    res_idx = 0;
    int64_t    bkt_val = 0;
    int32_t    ovl_idx = -1;
    int32_t    nr = 0;
};

static void __fastcall fake_dbdaa0(void* ship_v, void* ovl_v) {
    auto* ship = static_cast<FakeShip*>(ship_v);
    auto* ovl = static_cast<EcoOverlapTbl*>(ovl_v);
    if (ship->ovl_idx >= 0 && ship->ovl_idx < ovl->arr.size) {
        ovl->arr.data[ship->ovl_idx] = 1;
    }
}

static void __fastcall fake_t5_upkeep(void* ship_sub510, void* scratch_v, int32_t scale) {
    (void)scale;
    assert(scale == 100000);
    auto* ship = reinterpret_cast<FakeShip*>(static_cast<uint8_t*>(ship_sub510) - 0x510u);
    auto* sc = static_cast<EcoSrcTable*>(scratch_v);
    for (int32_t i = 0; i < ship->nr && i < 8; ++i) {
        sc->top.arr.data[i] += ship->top_writes[i];
    }
    if (ship->bkt_idx >= 0 && ship->bkt_idx < sc->buckets.size &&
        ship->res_idx >= 0 && ship->res_idx < sc->top.arr.size) {
        sc->buckets.data[ship->bkt_idx].arr.data[ship->res_idx] += ship->bkt_val;
    }
}

static int g_orig_eco_calls = 0;
static void __fastcall fake_orig_eco(void* ship_v, void* /*a2*/, void* ship_type_v, void* out_v) {
    ++g_orig_eco_calls;
    auto* stype = static_cast<const uint8_t*>(ship_type_v);
    if (stype[8] != 5u) return;
    auto* ship = static_cast<FakeShip*>(ship_v);
    auto* dst = static_cast<EcoDstTable*>(out_v);
    for (int32_t i = 0; i < dst->top_size && i < 8; ++i) {
        if (i == ship->ovl_idx) continue;
        dst->top_data[i] += ship->top_writes[i];
    }
    if (ship->bkt_idx >= 0 && ship->bkt_idx < dst->bkt_size &&
        ship->res_idx >= 0 && ship->res_idx < dst->buckets[ship->bkt_idx].size &&
        ship->res_idx != ship->ovl_idx) {
        dst->buckets[ship->bkt_idx].data[ship->res_idx] += ship->bkt_val;
    }
}

static int g_scope_depth = 0;
static int g_scope_enters = 0;
static void* g_last_scope_country = nullptr;
static bool fake_enter_scope(void* country) noexcept {
    ++g_scope_depth;
    ++g_scope_enters;
    g_last_scope_country = country;
    return true;
}
static void fake_leave_scope() noexcept {
    --g_scope_depth;
}
static int g_ai_calls = 0;
static int g_ai_seen_depth = 0;
static void __fastcall fake_ai_c83590(void*, void*, void*, void*) {
    ++g_ai_calls;
    g_ai_seen_depth = g_scope_depth;
}

static int g_orig_lock_calls = 0;
static void __fastcall fake_orig_lock(void*, const void*) {
    ++g_orig_lock_calls;
}

struct DstFixture {
    int32_t nr = 0;
    int32_t nb = 0;
    std::vector<int64_t> mem;
    std::vector<EcoDstBucket> bkts;
    EcoDstTable tbl{};

    void init(int32_t r, int32_t b) {
        nr = r; nb = b;
        mem.assign(static_cast<size_t>(1 + nb) * static_cast<size_t>(nr), 0);
        bkts.assign(nb > 0 ? nb : 1, EcoDstBucket{});
        tbl.top_data = mem.data();
        tbl.top_cap = nr;
        tbl.top_size = nr;
        tbl.buckets = (nb > 0) ? bkts.data() : nullptr;
        tbl.bkt_cap = nb;
        tbl.bkt_size = nb;
        for (int32_t i = 0; i < nb; ++i) {
            bkts[i].data = mem.data() + static_cast<size_t>(1 + i) * static_cast<size_t>(nr);
            bkts[i].cap = nr;
            bkts[i].size = nr;
        }
    }
};

static void test_mask_parsing() {
    CHECK(parse_mask_str(nullptr) == 0u, "null -> 0");
    CHECK(parse_mask_str(L"0") == 0u, "0 -> 0");
    CHECK(parse_mask_str(L"off") == 0u, "off -> 0");
    CHECK(parse_mask_str(L"7") == 7u, "7 -> 7");
    CHECK(parse_mask_str(L"0x05") == 5u, "0x05 -> 5");
    CHECK(parse_mask_str(L"all") == kAllMask, "all -> kAllMask");
    CHECK(parse_mask_str(L"0xff") == kAllMask, "0xff clamped to kAllMask");
}

static void test_ai_scope_reuse() {
    uint8_t null_country[0x40]{};
    uint8_t real_country[0x40]{};
    *reinterpret_cast<uint32_t*>(real_country + kCountryHandleOff) = 0x01000002u;

    uint8_t slots[3 * 16]{};
    *reinterpret_cast<void**>(slots + 2 * 16 + 8) = real_country;
    uint8_t pool[0x30]{};
    *reinterpret_cast<void**>(pool + kPoolSlotsPtrOff) = slots;
    *reinterpret_cast<uint32_t*>(pool + kPoolCapacityOff) = 3u;

    uint8_t ai_obj[0x400]{};
    *reinterpret_cast<uint32_t*>(ai_obj + kAiCountryHandleOff) = 0x01000002u;

    g_scope_depth = 0; g_scope_enters = 0; g_last_scope_country = nullptr;
    g_ai_calls = 0; g_ai_seen_depth = 0;

    TestHarnessConfig cfg{};
    cfg.active_mask = kBitAiC83590Scope;
    cfg.orig_ai_c83590 = &fake_ai_c83590;
    cfg.country_pool = pool;
    cfg.country_null = null_country;
    cfg.enter_scope = &fake_enter_scope;
    cfg.leave_scope = &fake_leave_scope;
    configure_test_harness(cfg);

    test_ai_c83590(ai_obj, nullptr, nullptr, nullptr);
    CHECK(g_ai_calls == 1, "ai called once");
    CHECK(g_scope_enters == 1, "scope entered once");
    CHECK(g_ai_seen_depth == 1, "depth was 1 inside ai");
    CHECK(g_scope_depth == 0, "depth restored to 0");
    CHECK(g_last_scope_country == real_country, "resolved exact country ptr");

    // Stale generation falls back to null_country
    *reinterpret_cast<uint32_t*>(ai_obj + kAiCountryHandleOff) = 0x02000002u;
    test_ai_c83590(ai_obj, nullptr, nullptr, nullptr);
    CHECK(g_last_scope_country == null_country, "stale gen -> null_country");

    reset_test_harness();
}

static void test_eco_t5_scratch_and_self_clear() {
    g_ship_info = FakeShipInfo{};
    g_orig_eco_calls = 0;

    // Non-multiple-of-4 resource count (33, matching live Stellaris!) and 12 buckets
    const int32_t nr = 33;
    const int32_t nb = 12;

    TestHarnessConfig cfg{};
    cfg.active_mask = kBitEcoT5Scratch;
    cfg.verify_enabled = true;
    cfg.has_avx2 = true;
    cfg.num_resources = nr;
    cfg.orig_eco_calc_one = &fake_orig_eco;
    cfg.fn_dbdaa0 = &fake_dbdaa0;
    cfg.fn_t5_upkeep = &fake_t5_upkeep;
    configure_test_harness(cfg);

    DstFixture dst;
    dst.init(nr, nb);
    DstFixture ref;
    ref.init(nr, nb);

    uint8_t stype_t5[16]{}; stype_t5[8] = 5u;
    uint8_t stype_norm[16]{}; stype_norm[8] = 1u;

    // Ship 1: writes top[0, 3, 7] and bkt[5][32] (tail element past multiple-of-4!), ovl_idx=3
    FakeShip s1;
    s1.nr = nr; s1.top_writes[0] = 150000; s1.top_writes[3] = 99999; s1.top_writes[7] = -42000;
    s1.bkt_idx = 5; s1.res_idx = 32; s1.bkt_val = 777777; s1.ovl_idx = 3;
    test_eco_calc_one_ship(&s1, nullptr, stype_t5, &dst.tbl);
    fake_orig_eco(&s1, nullptr, stype_t5, &ref.tbl);

    // Ship 2: ensures scratch self-cleared (zero leaks from Ship 1!), writes different bucket
    FakeShip s2;
    s2.nr = nr; s2.top_writes[1] = 500000;
    s2.bkt_idx = 11; s2.res_idx = 4; s2.bkt_val = -12345; s2.ovl_idx = -1;
    test_eco_calc_one_ship(&s2, nullptr, stype_t5, &dst.tbl);
    fake_orig_eco(&s2, nullptr, stype_t5, &ref.tbl);

    // Ship 3: overlap kills bucket entry
    FakeShip s3;
    s3.nr = nr; s3.bkt_idx = 2; s3.res_idx = 6; s3.bkt_val = 99999; s3.ovl_idx = 6;
    test_eco_calc_one_ship(&s3, nullptr, stype_t5, &dst.tbl);
    fake_orig_eco(&s3, nullptr, stype_t5, &ref.tbl);

    // Ship 4: early-out (stype[9] & 1)
    uint8_t stype_skip[16]{}; stype_skip[8] = 5u; stype_skip[9] = 1u;
    test_eco_calc_one_ship(&s2, nullptr, stype_skip, &dst.tbl);

    // Ship 5: normal ship passes through to orig
    const int before_norm = g_orig_eco_calls;
    test_eco_calc_one_ship(&s1, nullptr, stype_norm, &dst.tbl);
    CHECK(g_orig_eco_calls == before_norm + 1, "normal ship passthrough");

    CHECK(dst.mem == ref.mem, "bit-exact dst match across 3 T5 ships + self-clear");
    const StatsSnapshot st = get_stats();
    CHECK(st.eco_t5_fast == 3u, "eco_t5_fast == 3");
    CHECK(st.eco_t5_early_out == 1u, "eco_t5_early_out == 1");
    CHECK(st.eco_t5_xadd_top == 3u, "only 3 nonzero top xadds");
    CHECK(st.eco_t5_xadd_bkt == 2u, "only 2 nonzero bucket xadds");
    CHECK(st.verify_checks == 3u && st.verify_mismatches == 0u, "shadow verify 3/0");

    // Re-test scalar fallback (has_avx2 = false)
    cfg.has_avx2 = false;
    cfg.verify_enabled = false;
    configure_test_harness(cfg);
    dst.init(nr, nb);
    test_eco_calc_one_ship(&s1, nullptr, stype_t5, &dst.tbl);
    test_eco_calc_one_ship(&s2, nullptr, stype_t5, &dst.tbl);
    CHECK(dst.mem == ref.mem, "scalar path bit-exact match");

    reset_test_harness();
}

static void test_eco_t5_lock_skip_zero() {
    g_orig_lock_calls = 0;
    TestHarnessConfig cfg{};
    cfg.active_mask = kBitEcoT5SkipZero;
    cfg.orig_eco_t5_lock = &fake_orig_lock;
    configure_test_harness(cfg);

    DstFixture dst; dst.init(6, 3);
    std::vector<int64_t> smem(4 * 6, 0);
    std::vector<EcoSrcBucket> sbkts(3);
    EcoSrcTable src{};
    src.top.self_ptr = &src.top.arr;
    src.top.arr.data = smem.data();
    src.top.arr.size = 6;
    src.buckets.data = sbkts.data();
    src.buckets.size = 3;
    for (int b = 0; b < 3; ++b) {
        sbkts[b].self_ptr = &sbkts[b].arr;
        sbkts[b].arr.data = smem.data() + (1 + b) * 6;
        sbkts[b].arr.size = 6;
    }

    smem[2] = 100;
    smem[1 * 6 + 5] = -50;
    smem[3 * 6 + 0] = 9999999999LL;

    test_eco_t5_lock_xadd(&dst.tbl, &src);
    CHECK(dst.tbl.top_data[2] == 100, "top[2]==100");
    CHECK(dst.tbl.buckets[0].data[5] == -50, "bkt[0][5]==-50");
    CHECK(dst.tbl.buckets[2].data[0] == 9999999999LL, "bkt[2][0]==huge");

    const StatsSnapshot st = get_stats();
    CHECK(st.lock_calls == 1u, "lock_calls==1");
    CHECK(st.lock_xadd_done == 3u, "only 3 lock xadds executed");
    CHECK(st.lock_xadd_skip == 21u, "21 zero entries skipped");

    reset_test_harness();
}

} // namespace

int main() {
    test_mask_parsing();
    test_ai_scope_reuse();
    test_eco_t5_scratch_and_self_clear();
    test_eco_t5_lock_skip_zero();
    std::printf("[test_wave3] %d/%d checks passed (%d failed)\n", g_pass, g_pass + g_fail, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
