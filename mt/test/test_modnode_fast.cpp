#include "mod_fast_util.h"
#include "opt_modnode_fast.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("FAIL: %s\n", msg);
    }
}

struct ModEntry16 {
    int64_t  val;
    int32_t  id;
    uint32_t pad;
};

struct SyntheticMod {
    uint8_t storage[0xb8]{};
    std::vector<int32_t>    ids;
    std::vector<ModEntry16> vals;

    void set_accept(uint32_t mask) {
        std::memcpy(storage + 0xacu, &mask, sizeof(mask));
    }

    void sync() {
        int32_t* p_ids = ids.empty() ? nullptr : ids.data();
        int32_t cap_ids = static_cast<int32_t>(ids.capacity());
        int32_t sz_ids  = static_cast<int32_t>(ids.size());
        std::memcpy(storage + 0x10u, &p_ids, sizeof(p_ids));
        std::memcpy(storage + 0x18u, &cap_ids, sizeof(cap_ids));
        std::memcpy(storage + 0x1cu, &sz_ids, sizeof(sz_ids));

        ModEntry16* p_vals = vals.empty() ? nullptr : vals.data();
        int32_t cap_vals = static_cast<int32_t>(vals.capacity());
        int32_t sz_vals  = static_cast<int32_t>(vals.size());
        std::memcpy(storage + 0x38u, &p_vals, sizeof(p_vals));
        std::memcpy(storage + 0x40u, &cap_vals, sizeof(cap_vals));
        std::memcpy(storage + 0x44u, &sz_vals, sizeof(sz_vals));
    }

    void reserve_ids(int32_t need) {
        int32_t cur = static_cast<int32_t>(ids.size());
        if (need > cur) {
            ids.reserve(static_cast<size_t>(need * 2 + 8));
        }
        sync();
    }

    void reserve_vals(int32_t need) {
        int32_t cur = static_cast<int32_t>(vals.size());
        if (need > cur) {
            vals.reserve(static_cast<size_t>(need * 2 + 8));
        }
        sync();
    }
};

struct SyntheticNode {
    uint8_t storage[0x180]{};

    void set_accept(uint32_t mask) {
        std::memcpy(storage + 0xfcu, &mask, sizeof(mask));
    }
    void set_lock(uint32_t lock) {
        std::memcpy(storage + 0x124u, &lock, sizeof(lock));
    }
    void set_children(uint32_t cnt) {
        std::memcpy(storage + 0x138u, &cnt, sizeof(cnt));
    }
};

struct SyntheticStaticMod {
    uint8_t storage[0x100]{};
    std::vector<int32_t> ids;

    void sync() {
        int32_t* p = ids.empty() ? nullptr : ids.data();
        int32_t n  = static_cast<int32_t>(ids.size());
        std::memcpy(storage + 0x88u, &p, sizeof(p));
        std::memcpy(storage + 0x94u, &n, sizeof(n));
    }
};

// Mock tracking state
struct MockState {
    int      md_calls = 0;
    uint32_t md_last_mask = 0;
    void*    md_last_node = nullptr;

    int      add_calls = 0;
    uint32_t add_last_inc = 0;
    uint32_t add_last_exc = 0;
    int64_t  add_last_scale = 0;
    const void* add_last_src = nullptr;

    int      sc_calls = 0;
    uint32_t sc_last_inc = 0;
    int64_t  sc_last_pscale = 0;

    int      ml_orig_calls = 0;
};

MockState g_mock{};
SyntheticMod* g_active_dst = nullptr;

void __fastcall mock_mark_dirty(void* node, uint32_t mask) {
    ++g_mock.md_calls;
    g_mock.md_last_node = node;
    g_mock.md_last_mask = mask;
}

void __fastcall mock_mod_add_mod(
    void*, const void* src, void*, int64_t scale,
    uint32_t inc_mask, uint32_t exc_mask, void* const*)
{
    ++g_mock.add_calls;
    g_mock.add_last_src   = src;
    g_mock.add_last_scale = scale;
    g_mock.add_last_inc   = inc_mask;
    g_mock.add_last_exc   = exc_mask;
}

void __fastcall mock_add_scaled_child(
    void*, const void*, void*, int64_t parent_scale, uint32_t inc_mask)
{
    ++g_mock.sc_calls;
    g_mock.sc_last_pscale = parent_scale;
    g_mock.sc_last_inc    = inc_mask;
}

void __fastcall mock_orig_merge_linear(void*, const void*, int64_t) {
    ++g_mock.ml_orig_calls;
}

void __fastcall mock_res_ids(void* arr, int32_t new_cap) {
    uint8_t* dst = static_cast<uint8_t*>(arr) - 0x08u;
    if (g_active_dst && g_active_dst->storage == dst) {
        int32_t cur = static_cast<int32_t>(g_active_dst->ids.size());
        g_active_dst->ids.resize(static_cast<size_t>(cur));
        g_active_dst->reserve_ids(new_cap);
        g_active_dst->ids.resize(static_cast<size_t>(new_cap));
        // Note: reserve only; restore logical size after caller writes sz+1.
        // Simpler: resize backing storage via raw vector capacity update.
        g_active_dst->ids.resize(static_cast<size_t>(cur));
        g_active_dst->sync();
    }
}

void __fastcall mock_res_vals(void* arr, int32_t new_cap) {
    uint8_t* dst = static_cast<uint8_t*>(arr) - 0x30u;
    if (g_active_dst && g_active_dst->storage == dst) {
        int32_t cur = static_cast<int32_t>(g_active_dst->vals.size());
        g_active_dst->reserve_vals(new_cap);
        g_active_dst->vals.resize(static_cast<size_t>(cur));
        g_active_dst->sync();
    }
}

std::vector<uint8_t> make_defs(int count) {
    std::vector<uint8_t> defs(static_cast<size_t>(count) * 0xb0u, 0u);
    for (int i = 0; i < count; ++i) {
        uint32_t cat = (i % 4 == 0) ? 0x01u : (i % 4 == 1) ? 0x02u : (i % 4 == 2) ? 0x80000000u : 0xFFFFFFFFu;
        if (i == 7) cat = 0u;
        std::memcpy(defs.data() + static_cast<size_t>(i) * 0xb0u + 0x9cu, &cat, sizeof(cat));
    }
    return defs;
}

void test_mark_dirty_leaf_and_nonleaf() {
    uint8_t mgr[0x9a0]{};
    mgr[0x988] = 1u;
    auto defs = make_defs(64);
    mts::modnode_fast::TestHarnessConfig cfg{};
    cfg.mod_node_mgr   = mgr;
    cfg.mod_defs_table = defs.data();
    cfg.orig_mark_dirty = &mock_mark_dirty;
    mts::modnode_fast::configure_test_harness(cfg);
    g_mock = MockState{};

    SyntheticNode n;
    n.set_lock(0u);
    n.set_children(0u);
    mts::modnode_fast::test_mark_dirty(n.storage, 0x05u);
    check(g_mock.md_calls == 0, "leaf node skipped MarkDirtyChildren");

    mts::modnode_fast::test_mark_dirty(n.storage, 0u);
    check(g_mock.md_calls == 0, "zero mask skipped MarkDirtyChildren");

    n.set_lock(1u);
    n.set_children(0u);
    mts::modnode_fast::test_mark_dirty(n.storage, 0x05u);
    check(g_mock.md_calls == 1 && g_mock.md_last_mask == 0x05u, "locked node forwarded MarkDirtyChildren");

    n.set_lock(0u);
    n.set_children(3u);
    mts::modnode_fast::test_mark_dirty(n.storage, 0x0Au);
    check(g_mock.md_calls == 2 && g_mock.md_last_mask == 0x0Au, "non-leaf node forwarded MarkDirtyChildren");

    auto s = mts::modnode_fast::get_stats();
    check(s.md_zero_skips == 1 && s.md_leaf_skips == 1 && s.md_full_runs == 2, "md counters accurate");
}

void test_merge_linear_equivalence() {
    uint8_t mgr[0x9a0]{};
    mgr[0x988] = 1u;
    auto defs = make_defs(512);
    mts::modnode_fast::TestHarnessConfig cfg{};
    cfg.verify_enabled    = true;
    cfg.has_avx2          = true;
    cfg.mod_node_mgr      = mgr;
    cfg.mod_defs_table    = defs.data();
    cfg.orig_merge_linear = &mock_orig_merge_linear;
    cfg.fn_mod_res_ids    = &mock_res_ids;
    cfg.fn_mod_res_vals   = &mock_res_vals;
    mts::modnode_fast::configure_test_harness(cfg);
    g_mock = MockState{};

    // Test 1: dst == src fallback
    SyntheticMod same;
    same.set_accept(0xFFFFFFFFu);
    same.ids = { 1, 2 };
    same.vals = { { 100000, 1, 0 }, { 200000, 2, 0 } };
    same.sync();
    mts::modnode_fast::test_merge_linear(same.storage, same.storage, 100000);
    check(g_mock.ml_orig_calls == 1, "dst==src falls back to orig");

    // Test 2: Large merge (300 existing ids, 60 src entries incl. duplicates, filtered, huge values)
    SyntheticMod dst, src;
    dst.set_accept(0x80000001u); // matches cat 0x01, 0x80000000, 0xFFFFFFFF; excludes 0x02 & 0
    for (int i = 0; i < 300; ++i) {
        dst.ids.push_back(i);
        dst.vals.push_back({ static_cast<int64_t>(i + 1) * 100000LL, i, 0u });
    }
    dst.sync();
    // Keep vector size in sync via direct capacity helper: pre-size to avoid raw pointer UB in mock
    // Actually push dummy elements then track via separate vectors? Better: give huge reserve and resize up on append!
    dst.ids.reserve(512);
    dst.vals.reserve(512);
    // Keep backing storage large enough; update vectors' logical sizes after test.
    dst.sync();
    g_active_dst = &dst;

    for (int i = 0; i < 40; ++i) {
        int id = (i * 11) % 360; // hits existing & new >= 300 & filtered ids
        src.ids.push_back(id);
        int64_t v = (i == 5) ? 500000000000LL : static_cast<int64_t>((i - 10) * 50000LL);
        src.vals.push_back({ v, id, 0u });
    }
    // Duplicate new id inside src
    src.ids.push_back(400);
    src.vals.push_back({ 300000LL, 400, 0u });
    src.ids.push_back(400);
    src.vals.push_back({ 700000LL, 400, 0u });
    // Filtered id (7 has cat=0)
    src.ids.push_back(7);
    src.vals.push_back({ 999999LL, 7, 0u });
    src.sync();

    const int64_t scale = 150000LL; // 1.5x
    // Reference computation
    std::vector<int32_t> ref_ids = dst.ids;
    std::vector<ModEntry16> ref_vals = dst.vals;
    std::vector<uint32_t> ref_flags(512, 0u);
    for (size_t i = 0; i < src.vals.size(); ++i) {
        int32_t id = src.vals[i].id;
        uint32_t cat = 0;
        std::memcpy(&cat, defs.data() + static_cast<size_t>(id) * 0xb0u + 0x9cu, 4);
        if ((0x80000001u & cat) == 0u) continue;
        int64_t add_v = mts::modfast::fixed_mul_exact(src.vals[i].val, scale);
        int found = -1;
        for (size_t j = 0; j < ref_ids.size(); ++j) {
            if (ref_ids[j] == id) { found = static_cast<int>(j); break; }
        }
        if (found >= 0) {
            ref_vals[static_cast<size_t>(found)].val += add_v;
        } else {
            ref_ids.push_back(id);
            ref_vals.push_back({ add_v, id, 0u });
            ref_flags[static_cast<size_t>(id)] |= 0x20000000u;
        }
    }

    mts::modnode_fast::test_merge_linear(dst.storage, src.storage, scale);
    g_active_dst = nullptr;

    int32_t got_n = 0, got_vn = 0;
    std::memcpy(&got_n, dst.storage + 0x1cu, 4);
    std::memcpy(&got_vn, dst.storage + 0x44u, 4);
    check(got_n == static_cast<int32_t>(ref_ids.size()) && got_vn == got_n, "merge linear output count matches ref");

    const int32_t* got_ids = nullptr;
    const ModEntry16* got_vals = nullptr;
    std::memcpy(&got_ids, dst.storage + 0x10u, sizeof(got_ids));
    std::memcpy(&got_vals, dst.storage + 0x38u, sizeof(got_vals));
    bool all_eq = (got_n == static_cast<int32_t>(ref_ids.size()));
    for (int32_t i = 0; all_eq && i < got_n; ++i) {
        if (got_ids[i] != ref_ids[static_cast<size_t>(i)] ||
            got_vals[i].id != ref_vals[static_cast<size_t>(i)].id ||
            got_vals[i].val != ref_vals[static_cast<size_t>(i)].val) {
            all_eq = false;
        }
    }
    check(all_eq, "merge linear all 300+ ids and values bit-exact (incl. dup id & huge overflow mul)");

    bool flags_ok = true;
    for (int i = 0; i < 512; ++i) {
        uint32_t fl = 0;
        std::memcpy(&fl, defs.data() + static_cast<size_t>(i) * 0xb0u + 0xa8u, 4);
        if (fl != ref_flags[static_cast<size_t>(i)]) flags_ok = false;
    }
    check(flags_ok, "bit 29 (0x20000000) set ONLY on newly appended defs");

    auto s = mts::modnode_fast::get_stats();
    check(s.ml_hash_calls == 1 && s.verify_mismatches == 0, "large merge used TLS hash with 0 verify mismatches");

    // Test 3: small merge uses AVX2 path (dst_n < 24)
    SyntheticMod sdst, ssrc;
    sdst.set_accept(0xFFFFFFFFu);
    sdst.ids = { 1, 2, 3, 4, 5, 6, 8, 9, 10, 11 };
    for (int32_t id : sdst.ids) sdst.vals.push_back({ 100000LL, id, 0u });
    sdst.ids.reserve(32);
    sdst.vals.reserve(32);
    sdst.sync();
    ssrc.ids = { 3, 10 };
    ssrc.vals = { { 50000LL, 3, 0u }, { -20000LL, 10, 0u } };
    ssrc.sync();
    mts::modnode_fast::test_merge_linear(sdst.storage, ssrc.storage, 100000LL);
    check(sdst.vals[2].val == 150000LL && sdst.vals[8].val == 80000LL, "small AVX2 merge updates values exact");
    check(mts::modnode_fast::get_stats().ml_avx2_calls == 1, "small merge used AVX2 path");
}

void test_lists_and_wrappers() {
    uint8_t mgr[0x9a0]{};
    mgr[0x988] = 1u;
    auto defs = make_defs(32);
    // id=0 -> cat 0x01, id=1 -> cat 0x02, id=2 -> cat 0x80000000, id=3 -> 0xFFFFFFFF
    mts::modnode_fast::TestHarnessConfig cfg{};
    cfg.verify_enabled      = true;
    cfg.mod_node_mgr        = mgr;
    cfg.mod_defs_table      = defs.data();
    cfg.orig_mark_dirty     = &mock_mark_dirty;
    cfg.fn_mod_add_mod      = &mock_mod_add_mod;
    cfg.fn_add_scaled_child = &mock_add_scaled_child;
    mts::modnode_fast::configure_test_harness(cfg);

    // Build 8883c0 list with 3 entries (40B each)
    SyntheticStaticMod sm0, sm1, sm2;
    sm0.ids = { 0 }; sm0.sync(); // cat 0x01
    sm1.ids = { 1 }; sm1.sync(); // cat 0x02
    sm2.ids = { 2 }; sm2.sync(); // cat 0x80000000
    uint8_t elem40[3 * 0x28]{};
    void* p0 = sm0.storage; int64_t sc0 = 100000;
    void* p1 = sm1.storage; int64_t sc1 = 200000;
    void* p2 = sm2.storage; int64_t sc2 = 300000;
    std::memcpy(elem40 + 0 * 0x28 + 0x08, &p0, 8); std::memcpy(elem40 + 0 * 0x28 + 0x18, &sc0, 8);
    std::memcpy(elem40 + 1 * 0x28 + 0x08, &p1, 8); std::memcpy(elem40 + 1 * 0x28 + 0x18, &sc1, 8);
    std::memcpy(elem40 + 2 * 0x28 + 0x08, &p2, 8); std::memcpy(elem40 + 2 * 0x28 + 0x18, &sc2, 8);
    uint8_t list40[0x20]{};
    uint8_t* ep = elem40; int32_t cnt3 = 3;
    std::memcpy(list40 + 0x08, &ep, 8);
    std::memcpy(list40 + 0x14, &cnt3, 4);

    // Leaf skip on 8883c0
    g_mock = MockState{};
    SyntheticNode leaf;
    leaf.set_accept(0x80000003u);
    leaf.set_lock(0u);
    leaf.set_children(0u);
    mts::modnode_fast::test_add_static_list(list40, leaf.storage, 0x0Fu);
    check(g_mock.add_calls == 3 && g_mock.md_calls == 0, "8883c0 leaf skipped MarkDirtyChildren");

    // Non-leaf batching on 8883c0
    g_mock = MockState{};
    SyntheticNode parent;
    parent.set_accept(0x80000003u);
    parent.set_lock(0u);
    parent.set_children(5u);
    mts::modnode_fast::test_add_static_list(list40, parent.storage, 0x80000003u);
    check(g_mock.add_calls == 3 && g_mock.md_calls == 1 && g_mock.md_last_mask == 0x80000003u,
          "8883c0 non-leaf batched 3 MarkDirtyChildren into 1 union mask");

    // Build 97b430 list with 2 entries (32B each at +0x250, count +0x25c)
    SyntheticMod m0, m1;
    m0.ids = { 0 }; m0.sync(); // 0x01
    m1.ids = { 1 }; m1.sync(); // 0x02
    uint8_t elem32[2 * 0x20]{};
    void* mp0 = m0.storage; uint32_t em0 = 0x01u;
    void* mp1 = m1.storage; uint32_t em1 = 0x02u;
    std::memcpy(elem32 + 0 * 0x20 + 0x00, &mp0, 8); std::memcpy(elem32 + 0 * 0x20 + 0x18, &em0, 4);
    std::memcpy(elem32 + 1 * 0x20 + 0x00, &mp1, 8); std::memcpy(elem32 + 1 * 0x20 + 0x18, &em1, 4);
    uint8_t list32[0x270]{};
    uint8_t* e32p = elem32; int32_t cnt2 = 2;
    std::memcpy(list32 + 0x250, &e32p, 8);
    std::memcpy(list32 + 0x25c, &cnt2, 4);

    g_mock = MockState{};
    mts::modnode_fast::test_add_scaled_list(list32, leaf.storage, 0xFFu);
    check(g_mock.sc_calls == 2 && g_mock.md_calls == 0, "97b430 leaf skipped MarkDirtyChildren");

    g_mock = MockState{};
    mts::modnode_fast::test_add_scaled_list(list32, parent.storage, 0x03u);
    check(g_mock.sc_calls == 2 && g_mock.md_calls == 1 && g_mock.md_last_mask == 0x03u,
          "97b430 non-leaf batched 2 MarkDirtyChildren into 1 union mask");

    // 59eef0 leaf skip + non-leaf + noop skip
    g_mock = MockState{};
    mts::modnode_fast::test_add_mod_scaled(leaf.storage, m0.storage, 100000LL);
    check(g_mock.add_calls == 1 && g_mock.md_calls == 0 && g_mock.add_last_inc == 0xFFFFFFFFu,
          "59eef0 leaf skipped MarkDirtyChildren");

    g_mock = MockState{};
    mts::modnode_fast::test_add_mod_scaled(parent.storage, m0.storage, 100000LL);
    check(g_mock.add_calls == 1 && g_mock.md_calls == 1 && g_mock.md_last_mask == 0x01u,
          "59eef0 non-leaf called MarkDirtyChildren with exact mask");

    g_mock = MockState{};
    SyntheticNode zero_node;
    zero_node.set_accept(0u);
    mts::modnode_fast::test_add_mod_scaled(zero_node.storage, m0.storage, 100000LL);
    check(g_mock.add_calls == 0 && g_mock.md_calls == 0, "59eef0 skipped zero accept mask");

    // 84e440 leaf skip + exc_mask forwarding + non-leaf + disjoint inc_mask skip
    uint32_t exc = 0x10u;
    g_mock = MockState{};
    mts::modnode_fast::test_add_mod_masked(leaf.storage, m0.storage, 120000LL, 0x01u, &exc);
    check(g_mock.add_calls == 1 && g_mock.md_calls == 0 && g_mock.add_last_exc == 0x10u,
          "84e440 leaf skipped MarkDirtyChildren and forwarded exc_mask");

    g_mock = MockState{};
    mts::modnode_fast::test_add_mod_masked(parent.storage, m0.storage, 120000LL, 0x01u, &exc);
    check(g_mock.add_calls == 1 && g_mock.md_calls == 1 && g_mock.md_last_mask == 0x01u,
          "84e440 non-leaf marked dirty exact");

    g_mock = MockState{};
    mts::modnode_fast::test_add_mod_masked(parent.storage, m0.storage, 120000LL, 0x04u, &exc);
    check(g_mock.add_calls == 0 && g_mock.md_calls == 0, "84e440 disjoint inc_mask skipped");

    check(mts::modnode_fast::get_stats().verify_mismatches == 0, "0 verify mismatches across lists/wrappers");
}

void test_hash_wrap_and_dense_table() {
    auto defs = make_defs(16);
    mts::modfast::reset_dense_def_cat(defs.data());
    check(mts::modfast::lookup_def_cat_dense(defs.data(), 2) == 0x80000000u, "dense table preserves bit 31");
    check(mts::modfast::lookup_def_cat_dense(defs.data(), 3) == 0xFFFFFFFFu, "dense table preserves 0xFFFFFFFF");
    check(mts::modfast::lookup_def_cat_dense(defs.data(), 7) == 0u, "dense table preserves 0");

    // Change defs pointer -> automatic invalidation
    auto defs2 = make_defs(16);
    uint32_t new_cat = 0x12345678u;
    std::memcpy(defs2.data() + 7u * 0xb0u + 0x9cu, &new_cat, 4);
    check(mts::modfast::lookup_def_cat_dense(defs2.data(), 7) == 0x12345678u, "dense table invalidates on defs ptr change");

    // ModIdHashTable wraparound + duplicate first-match + grow
    mts::modfast::ModIdHashTable ht;
    int32_t ids[5] = { 10, 20, 10, 30, 40 };
    check(ht.build_from(ids, 5, 10), "hash build_from ok");
    check(ht.find(10) == 0 && ht.find(20) == 1 && ht.find(30) == 3 && ht.find(99) == -1,
          "hash preserves first-match semantics");

    ht.gen = 0xFFFFFFFFu;
    ht.begin_build();
    check(ht.gen == 1u && ht.find(10) == -1, "hash generation wraparound clears stale entries");

    std::vector<int32_t> big(700);
    for (int32_t i = 0; i < 700; ++i) big[static_cast<size_t>(i)] = i * 3 + 1;
    check(ht.build_from(big.data(), 700, 100), "hash grows beyond 1024 slots");
    bool ok = true;
    for (int32_t i = 0; i < 700; ++i) {
        if (ht.find(i * 3 + 1) != i) ok = false;
    }
    check(ok, "hash 700 entries all exact after growth");
}

void test_mask_parser_and_combine() {
    check(mts::modnode_fast::parse_mask_str(L"0") == 0u, "parse 0");
    check(mts::modnode_fast::parse_mask_str(L"255") == 0xFFu, "parse 255");
    check(mts::modnode_fast::parse_mask_str(L"0xff") == 0xFFu, "parse 0xff");
    check(mts::modnode_fast::parse_mask_str(L"0x1ff") == 0xFFu, "parse clamps to kAllMask");
    check(mts::modnode_fast::parse_mask_str(L"invalid") == 0u, "parse invalid returns 0");

    check(mts::modfast::combine_dirty_cat_mask(0xFFFFFFFFu, 0x05u, 0xFFFFFFFFu) == 0x05u, "combine sentinel dst/inc");
    check(mts::modfast::combine_dirty_cat_mask(0x03u, 0xFFFFFFFFu, 0x06u) == 0x02u, "combine sentinel src");
    check(mts::modfast::combine_dirty_cat_mask(0x03u, 0x05u, 0x06u) == 0x00u, "combine disjoint -> 0");
    check(mts::modfast::combine_dirty_cat_mask(0xFFFFFFFFu, 0xFFFFFFFFu, 0x80000000u) == 0x80000000u, "combine preserves bit 31");
}

} // namespace

int main() {
    test_mark_dirty_leaf_and_nonleaf();
    test_merge_linear_equivalence();
    test_lists_and_wrappers();
    test_hash_wrap_and_dense_table();
    test_mask_parser_and_combine();
    mts::modnode_fast::reset_test_harness();
    std::printf("SUMMARY: pass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
