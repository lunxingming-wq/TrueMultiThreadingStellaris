#include "opt_modnode_lazy.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#include <windows.h>

namespace mnl = mts::modnode_lazy;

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

struct MockSlot {
    uint64_t meta;
    void*    ptr;
};

struct MockPool {
    uint8_t   pad0[0x18];
    MockSlot* slots;
    uint32_t  capacity;
    int32_t   max_id;
};

struct MockMod {
    void**   vtable;
    uint8_t  pad08[0x08];
    int32_t* ids_data;
    int32_t  ids_cap;
    int32_t  ids_size;
    uint8_t  pad20[0x18];
    uint64_t* vals_data;
    int32_t  vals_cap;
    int32_t  vals_size;
    uint8_t  pad48[0x48];
    void*    children_data;
    uint8_t  pad98[0x04];
    int32_t  children_size;
    uint8_t  pada0[0x08];
    int32_t  track_depth;
    uint8_t  padac[0x54];
};
static_assert(offsetof(MockMod, ids_data)      == mnl::kModIdsDataOff, "ids_data offset");
static_assert(offsetof(MockMod, ids_cap)       == mnl::kModIdsCapOff, "ids_cap offset");
static_assert(offsetof(MockMod, ids_size)      == mnl::kModIdsSizeOff, "ids_size offset");
static_assert(offsetof(MockMod, vals_data)     == mnl::kModValsDataOff, "vals_data offset");
static_assert(offsetof(MockMod, vals_cap)      == mnl::kModValsCapOff, "vals_cap offset");
static_assert(offsetof(MockMod, vals_size)     == mnl::kModValsSizeOff, "vals_size offset");
static_assert(offsetof(MockMod, children_size) == mnl::kModChildrenSizeOff, "children_size offset");
static_assert(offsetof(MockMod, track_depth)   == mnl::kModTrackDepthOff, "track_depth offset");

struct MockOwner {
    uint8_t storage[0x1400]{};
    int32_t  ids_buf[8]{};
    uint64_t vals_buf[16]{};

    uint8_t* node(uint32_t cls) noexcept { return storage + mnl::kClassSpecs[cls].node_off; }
    MockMod* mod(uint32_t cls) noexcept { return reinterpret_cast<MockMod*>(storage + mnl::kClassSpecs[cls].mod_off); }

    void init(uint32_t cls, uint32_t handle) noexcept {
        std::memset(storage, 0, sizeof(storage));
        *reinterpret_cast<uint32_t*>(storage + mnl::kClassSpecs[cls].handle_off) = handle;
        MockMod* m = mod(cls);
        m->ids_data      = ids_buf;
        m->ids_cap       = 8;
        m->ids_size      = 0;
        m->vals_data     = vals_buf;
        m->vals_cap      = 8;
        m->vals_size     = 0;
        m->children_size = 0;
        m->track_depth   = 1;
        InitializeSRWLock(reinterpret_cast<PSRWLOCK>(node(cls) + mnl::kModNodeSrwLockOff));
    }
};

std::atomic<int> g_rebuild_calls[mnl::kNumClasses]{};
std::atomic<int> g_children_built[mnl::kNumClasses]{};
std::atomic<int> g_clone_observed_children{0};
std::atomic<int> g_clone_calls{0};
uint8_t          g_mock_mgr[0x1000]{};
std::atomic<int> g_mgr_was_zero_during_mat{0};
bool             g_drift_on_mat = false;

void __fastcall mock_clear(void* mod_ptr, void*) {
    auto* m = static_cast<MockMod*>(mod_ptr);
    m->ids_size      = 0;
    m->vals_size     = 0;
    m->children_size = 0;
}

template <uint32_t C>
void __fastcall mock_rebuild(void* owner_ptr, void* node_ptr) {
    auto* o = static_cast<MockOwner*>(owner_ptr);
    auto* m = reinterpret_cast<MockMod*>(static_cast<uint8_t*>(node_ptr) + mnl::kModNodeModOff);
    g_rebuild_calls[C].fetch_add(1, std::memory_order_relaxed);
    const uint32_t h = *reinterpret_cast<const uint32_t*>(o->storage + mnl::kClassSpecs[C].handle_off);
    const int32_t base = static_cast<int32_t>(C * 100u + (h & 0xffu));
    const int32_t drift = (g_drift_on_mat && m->track_depth > 0) ? 999 : 0;

    o->ids_buf[0]     = base + 1;
    o->ids_buf[1]     = base + 2;
    m->ids_size       = 2;
    o->vals_buf[0]    = static_cast<uint64_t>(base + 10 + drift);
    o->vals_buf[1]    = static_cast<uint64_t>(base + 1);
    o->vals_buf[2]    = static_cast<uint64_t>(base + 20);
    o->vals_buf[3]    = static_cast<uint64_t>(base + 2);
    m->vals_size      = 2;
    if (m->track_depth > 0) {
        if (g_mock_mgr[mnl::kModMgrTrackDirtyOff] == 0u) {
            g_mgr_was_zero_during_mat.fetch_add(1, std::memory_order_relaxed);
        }
        m->children_size = 3 + static_cast<int32_t>(C);
        g_children_built[C].fetch_add(1, std::memory_order_relaxed);
    }
}

void* __fastcall mock_clone(const void* src_ptr, void*) {
    const auto* m = static_cast<const MockMod*>(src_ptr);
    g_clone_calls.fetch_add(1, std::memory_order_relaxed);
    g_clone_observed_children.store(m->children_size, std::memory_order_relaxed);
    return const_cast<void*>(src_ptr);
}

void reset_counters() {
    for (size_t c = 0; c < mnl::kNumClasses; ++c) {
        g_rebuild_calls[c].store(0);
        g_children_built[c].store(0);
    }
    g_clone_observed_children.store(0);
    g_clone_calls.store(0);
    g_mgr_was_zero_during_mat.store(0);
    g_drift_on_mat = false;
    g_mock_mgr[mnl::kModMgrTrackDirtyOff] = 1u;
}

void test_mask_parsing() {
    check(mnl::parse_mask_str(nullptr) == 0u, "mask null -> 0");
    check(mnl::parse_mask_str(L"0") == 0u, "mask 0 -> 0");
    check(mnl::parse_mask_str(L"63") == 0x3fu, "mask 63 -> 0x3f");
    check(mnl::parse_mask_str(L"0x3f") == 0x3fu, "mask 0x3f -> 0x3f");
    check(mnl::parse_mask_str(L"0xff") == 0x3fu, "mask clamps to 6 bits");
}

void test_all_6_classes_elide_and_tooltip_materialize() {
    reset_counters();
    std::vector<MockOwner> owners(mnl::kNumClasses);
    std::vector<MockSlot>  slots[mnl::kNumClasses];
    MockPool pools[mnl::kNumClasses]{};
    MockOwner nulls[mnl::kNumClasses]{};

    mnl::TestHarnessConfig cfg{};
    cfg.active_mask    = mnl::kAllClassMask;
    cfg.verify_enabled = true;
    cfg.timing_enabled = true;
    cfg.mod_node_mgr   = g_mock_mgr;
    cfg.fn_clear_mod   = &mock_clear;

    mnl::RebuildFn origs[mnl::kNumClasses] = {
        &mock_rebuild<0>, &mock_rebuild<1>, &mock_rebuild<2>,
        &mock_rebuild<3>, &mock_rebuild<4>, &mock_rebuild<5>,
    };
    for (uint32_t c = 0; c < mnl::kNumClasses; ++c) {
        const uint32_t handle = (0x05u << 24) | 1u;
        owners[c].init(c, handle);
        slots[c].resize(4);
        slots[c][1].ptr = &owners[c];
        pools[c].slots    = slots[c].data();
        pools[c].capacity = 4u;
        pools[c].max_id   = 3;
        cfg.pools[c]          = &pools[c];
        cfg.null_sentinels[c] = &nulls[c];
        cfg.orig_rebuild[c]   = origs[c];
    }
    check(mnl::configure_test_harness(cfg), "harness configured");

    for (uint32_t c = 0; c < mnl::kNumClasses; ++c) {
        const uint32_t handle = (0x05u << 24) | 1u;
        mnl::test_invoke_detour(c, &owners[c], owners[c].node(c));
        check(owners[c].mod(c)->track_depth == 1, "track_depth restored to 1");
        check(owners[c].mod(c)->children_size == 0, "m_Children elided");
        check(owners[c].mod(c)->ids_size == 2, "sim ids preserved");
        check(mnl::is_elided_for_test(c, handle), "slot marked elided");

        // Drift simulation input before tooltip hover -> must restore pre-hover sim vals!
        g_drift_on_mat = true;
        mnl::test_ensure_tooltip(owners[c].mod(c));
        g_drift_on_mat = false;
        check(!mnl::is_elided_for_test(c, handle), "slot materialized after tooltip");
        check(owners[c].mod(c)->children_size == static_cast<int32_t>(3 + c), "m_Children materialized");
        const uint64_t want_v0 = static_cast<uint64_t>(c * 100u + 1u + 10u);
        check(owners[c].vals_buf[0] == want_v0, "pre-hover sim value restored");
        check(g_mock_mgr[mnl::kModMgrTrackDirtyOff] == 1u, "mgr dirty flag restored");
    }
    check(g_mgr_was_zero_during_mat.load() == static_cast<int>(mnl::kNumClasses),
          "mgr[0x988] suppressed during UI tooltip materialization");

    const auto s = mnl::get_stats();
    for (uint32_t c = 0; c < mnl::kNumClasses; ++c) {
        check(s.cls[c].elided == 1u, "elided == 1");
        check(s.cls[c].verify_checks == 1u, "verify check ran");
        check(s.cls[c].verify_mismatches == 0u, "verify mismatches == 0");
        check(s.cls[c].tooltip_mat == 1u, "tooltip_mat == 1");
        check(s.cls[c].sim_restored == 1u, "sim_restored == 1");
    }
    mnl::reset_test_harness();
}

void test_s5d1_src_clone_and_handle_mismatch_rejection() {
    reset_counters();
    MockOwner owner{};
    MockOwner null_obj{};
    MockSlot slots[4]{};
    MockPool pool{};
    const uint32_t handle = (0x07u << 24) | 2u;
    owner.init(0, handle);
    slots[2].ptr  = &owner;
    pool.slots    = slots;
    pool.capacity = 4u;
    pool.max_id   = 3;

    mnl::TestHarnessConfig cfg{};
    cfg.active_mask       = 0x01u;
    cfg.mod_node_mgr      = g_mock_mgr;
    cfg.fn_clear_mod      = &mock_clear;
    cfg.pools[0]          = &pool;
    cfg.null_sentinels[0] = &null_obj;
    cfg.orig_rebuild[0]   = &mock_rebuild<0>;
    check(mnl::configure_test_harness(cfg), "harness configured for s5d1 test");

    mnl::test_invoke_detour(0, &owner, owner.node(0));
    check(owner.mod(0)->children_size == 0, "elided before clone_src_safe");

    // Wrong node offset must pass through without eliding
    MockOwner wrong{};
    wrong.init(0, handle);
    auto* wrong_mod = reinterpret_cast<MockMod*>(wrong.storage + 0x40u + mnl::kModNodeModOff);
    wrong_mod->track_depth = 1;
    mnl::test_invoke_detour(0, &wrong, wrong.storage + 0x40u);
    check(g_children_built[0].load() == 1, "wrong node_off passed through");

    // Stale generation handle must NOT materialize
    *reinterpret_cast<uint32_t*>(owner.storage + mnl::kClassSpecs[0].handle_off) = (0x08u << 24) | 2u;
    mnl::test_ensure_tooltip(owner.mod(0));
    check(owner.mod(0)->children_size == 0, "stale handle did not materialize");

    // Restore valid handle -> clone_src_safe MUST materialize BEFORE calling clone_fn
    *reinterpret_cast<uint32_t*>(owner.storage + mnl::kClassSpecs[0].handle_off) = handle;
    void* res = mnl::test_clone_src_safe(owner.mod(0), nullptr, &mock_clone);
    check(res == owner.mod(0), "clone_src_safe returns cloned ptr");
    check(g_clone_observed_children.load() == 3, "clone_fn observed materialized children");
    check(g_mock_mgr[mnl::kModMgrTrackDirtyOff] == 1u, "mgr untouched on s5d1 src mat");
    check(g_mgr_was_zero_during_mat.load() == 0, "mgr[0x988] NOT mutated on s5d1 path");

    // Non-tracked modifier passes straight through to clone_fn
    MockMod external{};
    external.children_size = 7;
    void* ext_res = mnl::test_clone_src_safe(&external, nullptr, &mock_clone);
    check(ext_res == &external && g_clone_observed_children.load() == 7, "non-tracked src passthrough");

    // Unrelated stack address matching nothing does not crash or touch memory
    mnl::test_ensure_tooltip(&external);
    mnl::reset_test_harness();
}

void test_concurrent_src_clones_and_tooltip() {
    reset_counters();
    MockOwner owner{};
    MockOwner null_obj{};
    MockSlot slots[4]{};
    MockPool pool{};
    const uint32_t handle = (0x02u << 24) | 1u;
    owner.init(1, handle);
    slots[1].ptr  = &owner;
    pool.slots    = slots;
    pool.capacity = 4u;
    pool.max_id   = 3;

    mnl::TestHarnessConfig cfg{};
    cfg.active_mask       = 0x02u;
    cfg.mod_node_mgr      = g_mock_mgr;
    cfg.fn_clear_mod      = &mock_clear;
    cfg.pools[1]          = &pool;
    cfg.null_sentinels[1] = &null_obj;
    cfg.orig_rebuild[1]   = &mock_rebuild<1>;
    check(mnl::configure_test_harness(cfg), "harness configured for concurrency");

    mnl::test_invoke_detour(1, &owner, owner.node(1));
    std::vector<std::thread> threads;
    std::atomic<int> bad_obs{0};
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&]() {
            for (int i = 0; i < 64; ++i) {
                mnl::test_clone_src_safe(owner.mod(1), nullptr, &mock_clone);
                if (owner.mod(1)->children_size != 4) {
                    bad_obs.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto& th : threads) th.join();
    check(bad_obs.load() == 0, "all concurrent clones saw materialized children");
    const auto s = mnl::get_stats();
    check(s.cls[1].src_mat == 1u, "exactly 1 thread materialized under SRWLOCK");
    check(s.cls[1].src_shared_clones == 512u, "all 512 clones ran under shared SRWLOCK");
    mnl::reset_test_harness();
}

} // namespace

int main() {
    std::printf("=== opt_modnode_lazy Unit & Concurrency Test Suite ===\n");
    test_mask_parsing();
    test_all_6_classes_elide_and_tooltip_materialize();
    test_s5d1_src_clone_and_handle_mismatch_rejection();
    test_concurrent_src_clones_and_tooltip();
    std::printf("SUMMARY: pass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
