#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "config.h"
#include "hook.h"
#include "opt_design_memo.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#include <windows.h>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* label) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("[FAIL] %s\n", label);
    }
}

using namespace mts::design_memo;

// ============================================================================
// Mock Game Structures (matching audited 4.6.2 offsets)
// ============================================================================

struct MockComp {
    uint8_t bytes[0x900]{};

    void set_weight_meta(uintptr_t mods_ptr, int64_t base_val, int32_t mod_count) {
        *reinterpret_cast<uintptr_t*>(bytes + rva::kCompModsPtrOff)    = mods_ptr;
        *reinterpret_cast<int64_t*>(bytes + rva::kCompBaseWeightOff)   = base_val;
        *reinterpret_cast<int32_t*>(bytes + rva::kCompModCountOff)     = mod_count;
    }

    void set_type_info(uintptr_t type_info_ptr) {
        *reinterpret_cast<uintptr_t*>(bytes + rva::kCompTypeInfoOff) = type_info_ptr;
    }
};

struct MockTypeSub {
    uint8_t bytes[0x180]{};
    void set_special(uint8_t v) { bytes[rva::kTypeSubSpecialFlagOff] = v; }
};

struct MockTypeInfo {
    uint8_t bytes[0x120]{};
    void set_sub(MockTypeSub* sub) {
        *reinterpret_cast<uintptr_t*>(bytes + rva::kTypeInfoSubOff) = reinterpret_cast<uintptr_t>(sub);
    }
};

struct MockSlotArray {
    uint8_t bytes[4 * rva::kSlotStrideBytes]{};
    void set_slot(int idx, uintptr_t slot_id, uintptr_t comp) {
        uint8_t* s = bytes + static_cast<size_t>(idx) * rva::kSlotStrideBytes;
        *reinterpret_cast<uintptr_t*>(s + rva::kSlotIdOff)   = slot_id;
        *reinterpret_cast<uintptr_t*>(s + rva::kSlotCompOff) = comp;
    }
};

struct MockSection {
    uint8_t bytes[0x70]{};
    void set_slots(MockSlotArray* arr, int32_t count) {
        *reinterpret_cast<uintptr_t*>(bytes + rva::kSectionSlotsPtrOff) = reinterpret_cast<uintptr_t>(arr->bytes);
        *reinterpret_cast<int32_t*>(bytes + rva::kSectionSlotsCntOff)   = count;
    }
};

struct MockDesign {
    uint8_t bytes[0x50]{};
    void set_sections(uintptr_t* arr, int32_t count) {
        *reinterpret_cast<uintptr_t*>(bytes + rva::kDesignSectionsPtrOff) = reinterpret_cast<uintptr_t>(arr);
        *reinterpret_cast<int32_t*>(bytes + rva::kDesignSectionsCntOff)   = count;
    }
    void set_extras(uintptr_t* arr, int32_t count) {
        *reinterpret_cast<uintptr_t*>(bytes + rva::kDesignExtraPtrOff) = reinterpret_cast<uintptr_t>(arr);
        *reinterpret_cast<int32_t*>(bytes + rva::kDesignExtraCntOff)   = count;
    }
};

struct MockScope {
    uint8_t bytes[rva::kScopeSnapshotBytes]{};
    MockScope(uint32_t country_id = 1u) {
        *reinterpret_cast<uint32_t*>(bytes + 0x10u) = country_id;
    }
};

// Mock global state for callbacks
struct MockCtrl {
    int64_t  weight_calls          = 0;
    int64_t  gate_calls            = 0;
    int64_t  weight_bias           = 0;
    bool     mutate_scope_in_orig  = false;
    bool     return_wrong_ptr      = false;
    bool     advance_rng_on_weight = false;
    bool     advance_rng_on_gate   = false;
    bool     flip_weight_on_call_n = false;
    int64_t  flip_weight_target    = 0;
    bool     flip_gate_on_call_n   = false;
    int64_t  flip_gate_target      = 0;
    uint32_t rng_val               = 100u;
    uint8_t  debug_byte            = 0u;
    int64_t  dummy_out             = -999;
};

thread_local MockCtrl g_ctrl{};
thread_local int64_t t_local_weight_offset = 0;

uint64_t __fastcall mock_orig_design_at(void*, void*, void*, void*, uint32_t) { return 0x1111u; }
uint64_t __fastcall mock_orig_design_aux(void*, void*, uint8_t, uint32_t, void*) { return 0x2222u; }

int64_t* __fastcall mock_orig_weight_at(uintptr_t comp, int64_t* out_w, uintptr_t scope) {
    ++g_ctrl.weight_calls;
    if (g_ctrl.advance_rng_on_weight) {
        ++g_ctrl.rng_val;
    }
    const uint32_t country_id = *reinterpret_cast<const uint32_t*>(scope + 0x10u);
    const int64_t base_val = *reinterpret_cast<const int64_t*>(comp + rva::kCompBaseWeightOff);
    int64_t val = base_val + static_cast<int64_t>(country_id) * 100 + g_ctrl.weight_bias + t_local_weight_offset;
    if (g_ctrl.flip_weight_on_call_n && g_ctrl.weight_calls == g_ctrl.flip_weight_target) {
        val += 777;
    }
    if (g_ctrl.mutate_scope_in_orig) {
        *reinterpret_cast<uint8_t*>(scope + 0x40u) ^= 0x5Au;
    }
    *out_w = val;
    if (g_ctrl.return_wrong_ptr) {
        g_ctrl.dummy_out = val;
        return &g_ctrl.dummy_out;
    }
    return out_w;
}

uint8_t __fastcall mock_orig_gate_at(
    uintptr_t comp,
    uintptr_t design,
    uintptr_t country,
    uintptr_t slot_obj,
    uint32_t  slot_type,
    uint8_t   is_hidden)
{
    ++g_ctrl.gate_calls;
    if (g_ctrl.advance_rng_on_gate) {
        ++g_ctrl.rng_val;
    }
    // Check installed slot 0 in section 0 if present so slot mutation affects result
    uintptr_t installed_comp = 0u;
    const int32_t sc = *reinterpret_cast<const int32_t*>(design + rva::kDesignSectionsCntOff);
    if (sc > 0) {
        const uintptr_t* secs = *reinterpret_cast<const uintptr_t* const*>(design + rva::kDesignSectionsPtrOff);
        if (secs && secs[0]) {
            const int32_t slot_cnt = *reinterpret_cast<const int32_t*>(secs[0] + rva::kSectionSlotsCntOff);
            if (slot_cnt > 0) {
                const uint8_t* slots = *reinterpret_cast<const uint8_t* const*>(secs[0] + rva::kSectionSlotsPtrOff);
                installed_comp = *reinterpret_cast<const uintptr_t*>(slots + rva::kSlotCompOff);
            }
        }
    }
    uint8_t res = static_cast<uint8_t>(
        ((comp ^ design ^ country ^ slot_obj ^ installed_comp ^ (slot_type << 2) ^ is_hidden) & 1u) != 0u);
    if (g_ctrl.flip_gate_on_call_n && g_ctrl.gate_calls == g_ctrl.flip_gate_target) {
        res ^= 1u;
    }
    return res;
}

void install_mock(bool aux_on, bool gate_on, uint64_t verify_limit, bool skip_ret = true) {
    g_ctrl = MockCtrl{};
    DesignMemoTestMockEnv env{};
    env.orig_design_at  = reinterpret_cast<void*>(&mock_orig_design_at);
    env.orig_design_aux = reinterpret_cast<void*>(&mock_orig_design_aux);
    env.orig_weight_at  = reinterpret_cast<void*>(&mock_orig_weight_at);
    env.orig_gate_at    = reinterpret_cast<void*>(&mock_orig_gate_at);
    env.p_global_rng    = &g_ctrl.rng_val;
    env.p_debug_byte    = &g_ctrl.debug_byte;
    env.skip_ret_check  = skip_ret;
    env.aux_enabled     = aux_on;
    env.gate_enabled    = gate_on;
    env.verify_limit    = verify_limit;
    configure_design_memo_test_mock_env(&env);
    reset_design_memo_stats();
}

// Callback runners to enter hk_design_at / hk_design_aux cleanly
using WorkFn = void (*)();
thread_local WorkFn g_scope_work = nullptr;
uint64_t __fastcall mock_work_design_at(void*, void*, void*, void*, uint32_t) {
    if (g_scope_work) {
        g_scope_work();
    }
    return 0xAAu;
}
uint64_t __fastcall mock_work_design_aux(void*, void*, uint8_t, uint32_t, void*) {
    if (g_scope_work) {
        g_scope_work();
    }
    return 0xBBu;
}

// ============================================================================
// Test 1: Pure helpers (verify limit parsing & design slot digest)
// ============================================================================

void test_helpers() {
    check(parse_design_memo_verify_limit(nullptr) == 0u, "parse null");
    check(parse_design_memo_verify_limit(L"") == 0u, "parse empty");
    check(parse_design_memo_verify_limit(L"   ") == 0u, "parse spaces");
    check(parse_design_memo_verify_limit(L"0") == 0u, "parse 0");
    check(parse_design_memo_verify_limit(L"1") == 1u, "parse 1");
    check(parse_design_memo_verify_limit(L"250") == 250u, "parse 250");
    check(parse_design_memo_verify_limit(L"all") == UINT64_MAX, "parse all");
    check(parse_design_memo_verify_limit(L"ALL") == UINT64_MAX, "parse ALL");
    check(parse_design_memo_verify_limit(L"invalid") == 0u, "parse invalid");

    MockSlotArray slots{};
    slots.set_slot(0, 0x101u, 0xAAAu);
    slots.set_slot(1, 0x102u, 0xBBBu);
    MockSection sec{};
    sec.set_slots(&slots, 2);
    uintptr_t sec_arr[1] = { reinterpret_cast<uintptr_t>(&sec) };
    uintptr_t extra_arr[1] = { 0x999u };
    MockDesign d{};
    d.set_sections(sec_arr, 1);
    d.set_extras(extra_arr, 1);

    uint64_t h1 = 0, h2 = 0, h3 = 0, h4 = 0;
    check(compute_design_slot_digest(reinterpret_cast<uintptr_t>(&d), &h1), "digest ok 1");
    check(compute_design_slot_digest(reinterpret_cast<uintptr_t>(&d), &h2) && h1 == h2, "digest deterministic");
    slots.set_slot(1, 0x102u, 0xCCCu);
    check(compute_design_slot_digest(reinterpret_cast<uintptr_t>(&d), &h3) && h3 != h1, "digest changes on slot comp");
    extra_arr[0] = 0x888u;
    check(compute_design_slot_digest(reinterpret_cast<uintptr_t>(&d), &h4) && h4 != h3, "digest changes on extra ptr");

    // Bounds checks
    uint64_t bad = 0;
    check(!compute_design_slot_digest(0u, &bad), "digest null design rejected");
    d.set_sections(sec_arr, rva::kMaxDigestSections + 1);
    check(!compute_design_slot_digest(reinterpret_cast<uintptr_t>(&d), &bad), "digest section overflow rejected");
    d.set_sections(sec_arr, 1);
    sec.set_slots(&slots, rva::kMaxDigestTotalSlots + 1);
    check(!compute_design_slot_digest(reinterpret_cast<uintptr_t>(&d), &bad), "digest slot overflow rejected");
    sec.set_slots(&slots, 2);
    d.set_extras(extra_arr, rva::kMaxDigestExtra + 1);
    check(!compute_design_slot_digest(reinterpret_cast<uintptr_t>(&d), &bad), "digest extra overflow rejected");
}

// ============================================================================
// Test 2: Default-off init & INI env-wins precedence
// ============================================================================

void test_default_off_and_ini() {
    SetEnvironmentVariableW(mts::kEnvDesignMemo, nullptr);
    SetEnvironmentVariableW(mts::kEnvDesignMemoAux, nullptr);
    SetEnvironmentVariableW(mts::kEnvDesignMemoGate, nullptr);
    SetEnvironmentVariableW(mts::kEnvDesignMemoVerify, nullptr);

    mts::MtContext ctx{};
    ctx.exe_base = 0x140000000ULL;
    const mts::OptModuleResult r = init_opt_design_memo(ctx);
    check(!r.enabled && !r.installed && r.hooks_ok == 0u, "default off init");

    // Pre-set env var overrides INI
    SetEnvironmentVariableW(mts::kEnvDesignMemoGate, L"0");
    const char ini[] =
        "MTS_OPT_DESIGN_MEMO = 1\n"
        "MTS_OPT_DESIGN_MEMO_AUX = 0\n"
        "MTS_OPT_DESIGN_MEMO_GATE = 1\n"
        "MTS_OPT_DESIGN_MEMO_VERIFY = all\n";
    const mts::IniLoadResult ir = mts::config_apply_ini_buffer(ini, sizeof(ini) - 1);
    check(ir.keys_loaded == 3u && ir.keys_skipped_env == 1u, "INI env-wins counts");
    check(mts::mts_env_bool(mts::kEnvDesignMemo, false) == true, "INI MEMO=1");
    check(mts::mts_env_bool(mts::kEnvDesignMemoAux, true) == false, "INI AUX=0");
    check(mts::mts_env_bool(mts::kEnvDesignMemoGate, true) == false, "env GATE=0 wins over INI GATE=1");

    SetEnvironmentVariableW(mts::kEnvDesignMemo, nullptr);
    SetEnvironmentVariableW(mts::kEnvDesignMemoAux, nullptr);
    SetEnvironmentVariableW(mts::kEnvDesignMemoGate, nullptr);
    SetEnvironmentVariableW(mts::kEnvDesignMemoVerify, nullptr);
}

// ============================================================================
// Test 3: Live PE64 verification (skipped cleanly when STELLARIS_V462_EXE unset)
// ============================================================================

struct PeSection {
    char     name[9];
    uint32_t va;
    uint32_t vsz;
    uint32_t ra;
    uint32_t rsz;
};

uint32_t pe_rva_to_off(const std::vector<PeSection>& secs, uint32_t rva) {
    for (const auto& s : secs) {
        const uint32_t span = (s.vsz > s.rsz) ? s.vsz : s.rsz;
        if (rva >= s.va && rva < s.va + span) {
            return s.ra + (rva - s.va);
        }
    }
    return UINT32_MAX;
}

bool is_branch_ret_or_rip(const uint8_t* p, size_t min_bytes, size_t* out_stolen) {
    size_t off = 0;
    while (off < min_bytes) {
        const mts::DecodedInsn d = mts::decode_x64_insn(p + off, 12u - off);
        if (d.len == 0) {
            return false;
        }
        if (d.is_rel32_br || d.is_rip_rel) {
            return false;
        }
        const uint8_t op = p[off];
        if ((op >= 0x70u && op <= 0x7fu) || op == 0xebu || op == 0xc2u || op == 0xc3u ||
            op == 0xe8u || op == 0xe9u || op == 0xecu)
        {
            return false;
        }
        off += d.len;
    }
    if (out_stolen) {
        *out_stolen = off;
    }
    return true;
}

void test_live_pe64() {
    wchar_t exe_path[MAX_PATH]{};
    const DWORD n = GetEnvironmentVariableW(L"STELLARIS_V462_EXE", exe_path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        std::printf("[SKIP] STELLARIS_V462_EXE unset; skipping live PE64 verification\n");
        return;
    }

    HANDLE h = CreateFileW(exe_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        std::printf("[SKIP] Cannot open STELLARIS_V462_EXE (%lu)\n", GetLastError());
        return;
    }
    LARGE_INTEGER fsz{};
    GetFileSizeEx(h, &fsz);
    std::vector<uint8_t> pe(static_cast<size_t>(fsz.QuadPart));
    DWORD total = 0;
    while (total < pe.size()) {
        const DWORD chunk = static_cast<DWORD>(
            (pe.size() - total) > (16u * 1024u * 1024u) ? (16u * 1024u * 1024u) : (pe.size() - total));
        DWORD got = 0;
        if (!ReadFile(h, pe.data() + total, chunk, &got, nullptr) || got == 0) {
            break;
        }
        total += got;
    }
    CloseHandle(h);
    check(total == pe.size(), "PE read full");

    const uint32_t pe_off = *reinterpret_cast<const uint32_t*>(pe.data() + 0x3cu);
    const uint32_t ts     = *reinterpret_cast<const uint32_t*>(pe.data() + pe_off + 8u);
    const uint16_t nsec   = *reinterpret_cast<const uint16_t*>(pe.data() + pe_off + 6u);
    const uint16_t optsz  = *reinterpret_cast<const uint16_t*>(pe.data() + pe_off + 20u);
    const uint32_t img_sz = *reinterpret_cast<const uint32_t*>(pe.data() + pe_off + 24u + 56u);
    check(ts == 0x6b12a621u, "PE TimeDateStamp 4.6.2 (9281)");
    check(img_sz == 0x03a68000u, "PE SizeOfImage 4.6.2 (9281)");

    std::vector<PeSection> secs;
    for (uint16_t i = 0; i < nsec; ++i) {
        const uint8_t* sh = pe.data() + pe_off + 24u + optsz + i * 40u;
        PeSection s{};
        std::memcpy(s.name, sh, 8);
        s.vsz = *reinterpret_cast<const uint32_t*>(sh + 8u);
        s.va  = *reinterpret_cast<const uint32_t*>(sh + 12u);
        s.rsz = *reinterpret_cast<const uint32_t*>(sh + 16u);
        s.ra  = *reinterpret_cast<const uint32_t*>(sh + 20u);
        secs.push_back(s);
    }

    const uint32_t pdata_rva = *reinterpret_cast<const uint32_t*>(pe.data() + pe_off + 24u + 112u + 3u * 8u);
    const uint32_t pdata_sz  = *reinterpret_cast<const uint32_t*>(pe.data() + pe_off + 24u + 112u + 3u * 8u + 4u);
    const uint32_t pdata_off = pe_rva_to_off(secs, pdata_rva);

    auto has_pdata_entry = [&](uint32_t target_rva) {
        for (uint32_t i = 0; i + 12u <= pdata_sz; i += 12u) {
            const uint32_t beg = *reinterpret_cast<const uint32_t*>(pe.data() + pdata_off + i);
            if (beg == target_rva) {
                return true;
            }
        }
        return false;
    };

    const DesignMemoVerifyEntry* tbl = nullptr;
    const size_t cnt = get_design_memo_verify_table(&tbl);
    check(cnt == 4u, "verify table count == 4");

    for (size_t i = 0; i < cnt; ++i) {
        const auto& e = tbl[i];
        const uint32_t off = pe_rva_to_off(secs, e.rva);
        check(off != UINT32_MAX, e.name);
        check(has_pdata_entry(e.rva), "pdata BeginAddress exact");
        check(std::memcmp(pe.data() + off, e.expected_bytes, e.len) == 0, "12B signature match");
        size_t stolen = 0;
        check(is_branch_ret_or_rip(pe.data() + off, 5u, &stolen) && stolen >= 5u, "stolen bytes safe");
    }

    // Zero overlap against all Track 1 / Track 2 / Track 3 / core hooks (16B guard band)
    const uint32_t other_rvas[] = {
        // auto_survey
        0x00e0f040u, 0x00ebc370u, 0x00eba5a0u,
        // month_edge Plan A (8ca7102)
        0x002fe420u, 0x017d78a0u, 0x007c6230u, 0x00544ff0u, 0x007c2070u,
        0x002d26e0u, 0x007b73b0u, 0x007e2f20u, 0x0071d9e0u, 0x003d7be0u,
        // load_guard (371b1c5)
        0x003dba80u, 0x003dbaf0u, 0x003dc710u,
        // dllmain sample hooks
        0x002ee290u, 0x002ef750u, 0x003015a0u, 0x002f9ac0u, 0x002ffd60u,
        0x00c37d30u, 0x00edec10u, 0x00c9a3a0u, 0x00e97860u, 0x00dbcd00u,
        0x008ebb90u, 0x00db8920u, 0x01d02d20u, 0x002e8420u, 0x00f831c0u,
        0x00f86a50u, 0x0035c6f0u,
    };
    for (size_t i = 0; i < cnt; ++i) {
        for (size_t j = i + 1; j < cnt; ++j) {
            const uint32_t d = (tbl[i].rva > tbl[j].rva) ? (tbl[i].rva - tbl[j].rva) : (tbl[j].rva - tbl[i].rva);
            check(d >= 16u, "pairwise RVA non-overlap");
        }
        for (uint32_t o : other_rvas) {
            const uint32_t d = (tbl[i].rva > o) ? (tbl[i].rva - o) : (o - tbl[i].rva);
            check(d >= 16u, "cross-module RVA non-overlap");
        }
    }

    // Verify exact E8 call sites for return-address guards
    auto check_e8_target = [&](uint32_t call_rva, uint32_t expected_dst, const char* label) {
        const uint32_t off = pe_rva_to_off(secs, call_rva);
        check(off != UINT32_MAX && pe[off] == 0xe8u, label);
        const int32_t rel = *reinterpret_cast<const int32_t*>(pe.data() + off + 1u);
        const uint32_t dst = static_cast<uint32_t>(call_rva + 5u + rel);
        check(dst == expected_dst, label);
    };
    check_e8_target(0x00e5d57au, rva::kWeightAt,  "e5d57a calls weightAt (ret 0xe5d57f)");
    check_e8_target(0x00e5d5a9u, rva::kGateAt,    "e5d5a9 calls gateAt (ret 0xe5d5ae)");
    check_e8_target(0x007e1c01u, rva::kDesignAt,  "7e1c01 calls designAt");
    check_e8_target(0x007e1c31u, rva::kDesignAux, "7e1c31 calls designAux");
    check_e8_target(0x007e1c47u, rva::kDesignAux, "7e1c47 calls designAux");
    check_e8_target(0x007e1c5du, rva::kDesignAux, "7e1c5d calls designAux");
}

// ============================================================================
// Test 4: weightAt memo parity, invalidation & edge cases
// ============================================================================

void test_weight_memo() {
    install_mock(true, false, 0u, true);

    static MockComp c1, c2;
    c1 = MockComp{};
    c2 = MockComp{};
    c1.set_weight_meta(0x1000u, 50, 2);
    c2.set_weight_meta(0x2000u, -10, 0);
    static MockScope sc1(7u);
    sc1 = MockScope(7u);

    // Out-of-scope bypass
    int64_t out = 0;
    int64_t* r = hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &out, reinterpret_cast<uintptr_t>(&sc1));
    check(r == &out && out == 750 && g_ctrl.weight_calls == 1, "weight out-of-scope bypass");

    DesignMemoTestMockEnv env{};
    env.orig_design_at  = reinterpret_cast<void*>(&mock_work_design_at);
    env.orig_design_aux = reinterpret_cast<void*>(&mock_work_design_aux);
    env.orig_weight_at  = reinterpret_cast<void*>(&mock_orig_weight_at);
    env.orig_gate_at    = reinterpret_cast<void*>(&mock_orig_gate_at);
    env.p_global_rng    = &g_ctrl.rng_val;
    env.p_debug_byte    = &g_ctrl.debug_byte;
    env.skip_ret_check  = true;
    env.aux_enabled     = true;
    env.gate_enabled    = false;
    configure_design_memo_test_mock_env(&env);
    reset_design_memo_stats();
    g_ctrl.weight_calls = 0;

    g_scope_work = []() {
        int64_t w = 0;
        int64_t* p = hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 750, "miss 1 c1");
        p = hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 750, "hit 1 c1");
        p = hk_weight_at(reinterpret_cast<uintptr_t>(&c2), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 690, "miss 1 c2 negative base");
        p = hk_weight_at(reinterpret_cast<uintptr_t>(&c2), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 690, "hit 1 c2");

        // Debug mode bypass
        g_ctrl.debug_byte = 1u;
        p = hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 750, "debug bypass c1");
        g_ctrl.debug_byte = 0u;

        // Component metadata change invalidates entry
        c1.set_weight_meta(0x1000u, 80, 2);
        p = hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 780, "comp base change recomputes");

        // Scope byte mutation triggers O(1) gen invalidation
        sc1.bytes[0x10u] = 9u;
        p = hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 980, "scope mutation invalidates");
        p = hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(p == &w && w == 980, "hit after scope change");
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    auto s = get_design_memo_stats();
    check(s.design_at_calls == 1u, "design_at_calls == 1");
    check(s.weight_hits == 3u && s.design_at_weight_hits == 3u, "weight hits == 3 in designAt");
    check(s.weight_misses == 4u, "weight misses == 4");
    check(s.weight_debug_bypass == 1u, "weight debug bypass == 1");
    check(s.weight_scope_changes == 1u, "weight scope changes == 1");
    check(g_ctrl.weight_calls == 5, "orig_weight_at called 5x (4 miss + 1 debug)");

    // Cross-call non-leakage: change weight_bias between two designAux calls
    g_ctrl.weight_bias = 1000;
    g_scope_work = []() {
        int64_t w = 0;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(w == 1980, "no cross-call stale cache");
        hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(w == 1980, "hit inside designAux");
    };
    hk_design_aux(nullptr, nullptr, 0u, 0u, nullptr);
    s = get_design_memo_stats();
    check(s.design_aux_calls == 1u && s.design_aux_weight_hits == 1u, "designAux hit counted separately");

    // In-place scope mutation during orig disables frame caching
    g_ctrl.weight_bias = 0;
    g_ctrl.mutate_scope_in_orig = true;
    g_scope_work = []() {
        int64_t w = 0;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c2), &w, reinterpret_cast<uintptr_t>(&sc1));
        hk_weight_at(reinterpret_cast<uintptr_t>(&c2), &w, reinterpret_cast<uintptr_t>(&sc1));
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.weight_scope_mutated == 1u && s.weight_fallbacks == 1u, "in-place scope mutation disables frame");

    // Wrong return pointer during orig disables frame caching
    g_ctrl.mutate_scope_in_orig = false;
    g_ctrl.return_wrong_ptr = true;
    g_scope_work = []() {
        int64_t w = 0;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c2), &w, reinterpret_cast<uintptr_t>(&sc1));
        hk_weight_at(reinterpret_cast<uintptr_t>(&c2), &w, reinterpret_cast<uintptr_t>(&sc1));
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.weight_wrong_ret == 1u && s.weight_fallbacks == 2u, "wrong return ptr disables frame");
    g_ctrl.return_wrong_ptr = false;

    // Return address guard rejects wrong caller
    env.skip_ret_check = false;
    env.mock_ret_weight = 0xDEADBEEFULL;
    configure_design_memo_test_mock_env(&env);
    reset_design_memo_stats();
    g_ctrl.weight_calls = 0;
    g_scope_work = []() {
        int64_t w = 0;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.weight_calls == 0u && g_ctrl.weight_calls == 1, "ret addr guard bypassed");

    // Recursion depth overflow beyond kMaxScopeDepth (4)
    env.skip_ret_check = true;
    configure_design_memo_test_mock_env(&env);
    reset_design_memo_stats();
    static int depth_left = 0;
    g_scope_work = []() {
        int64_t w = 0;
        g_ctrl.weight_bias = depth_left;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c1), &w, reinterpret_cast<uintptr_t>(&sc1));
        check(w == 980 + depth_left, "nested scope never consumes parent entries");
        if (--depth_left > 0) {
            hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
        }
    };
    // Warm up every table before testing overflow to isolate first-use faults.
    depth_left = 4;
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    reset_design_memo_stats();
    depth_left = 6;
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.design_at_calls == 6u && s.depth_overflows == 2u, "recursion depth overflow handled");
}

// ============================================================================
// Test 5: gateAt full 6-arg key, design slot digest mutation & special bypass
// ============================================================================

void test_gate_memo() {
    g_ctrl = MockCtrl{};
    DesignMemoTestMockEnv env{};
    env.orig_design_at  = reinterpret_cast<void*>(&mock_work_design_at);
    env.orig_design_aux = reinterpret_cast<void*>(&mock_work_design_aux);
    env.orig_weight_at  = reinterpret_cast<void*>(&mock_orig_weight_at);
    env.orig_gate_at    = reinterpret_cast<void*>(&mock_orig_gate_at);
    env.p_global_rng    = &g_ctrl.rng_val;
    env.p_debug_byte    = &g_ctrl.debug_byte;
    env.skip_ret_check  = true;
    env.aux_enabled     = true;
    env.gate_enabled    = true;
    configure_design_memo_test_mock_env(&env);
    reset_design_memo_stats();

    static MockTypeSub sub;
    static MockTypeInfo ti;
    static MockComp c;
    static MockSlotArray slots;
    static MockSection sec;
    static uintptr_t sec_arr[1];
    static MockDesign d;

    sub = MockTypeSub{};
    ti = MockTypeInfo{};
    c = MockComp{};
    slots = MockSlotArray{};
    sec = MockSection{};
    d = MockDesign{};

    sub.set_special(0u);
    ti.set_sub(&sub);
    c.set_type_info(reinterpret_cast<uintptr_t>(&ti));
    slots.set_slot(0, 0x10u, 0x100u);
    sec.set_slots(&slots, 1);
    sec_arr[0] = reinterpret_cast<uintptr_t>(&sec);
    d.set_sections(sec_arr, 1);

    g_scope_work = []() {
        const uintptr_t cp = reinterpret_cast<uintptr_t>(&c);
        const uintptr_t dp = reinterpret_cast<uintptr_t>(&d);
        const uint8_t r0 = hk_gate_at(cp, dp, 0x10u, 0x20u, 1u, 0u); // miss
        const uint8_t r1 = hk_gate_at(cp, dp, 0x10u, 0x20u, 1u, 0u); // hit
        const uint8_t r2 = hk_gate_at(cp, dp, 0x10u, 0x20u, 2u, 0u); // miss (slot_type changed!)
        const uint8_t r3 = hk_gate_at(cp, dp, 0x10u, 0x21u, 1u, 0u); // miss (slot_obj changed!)
        const uint8_t r4 = hk_gate_at(cp, dp, 0x10u, 0x20u, 1u, 1u); // miss (is_hidden changed!)
        check(r0 == r1, "gate hit matches");
        check(r2 == mock_orig_gate_at(cp, dp, 0x10u, 0x20u, 2u, 0u), "gate slot_type parity");
        check(r3 == mock_orig_gate_at(cp, dp, 0x10u, 0x21u, 1u, 0u), "gate slot_obj parity");
        check(r4 == mock_orig_gate_at(cp, dp, 0x10u, 0x20u, 1u, 1u), "gate is_hidden parity");

        // Mutate installed slot -> design_digest changes -> MUST miss and return new value
        slots.set_slot(0, 0x10u, 0x101u);
        const uint8_t r5 = hk_gate_at(cp, dp, 0x10u, 0x20u, 1u, 0u);
        check(r5 == static_cast<uint8_t>(r0 ^ 1u), "gate design mutation invalidated cache");

        // Special flag [+0x178] != 0 bypasses cache
        sub.set_special(1u);
        hk_gate_at(cp, dp, 0x10u, 0x20u, 1u, 0u);
        sub.set_special(0u);
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    const auto s = get_design_memo_stats();
    check(s.gate_calls == 7u && s.gate_hits == 1u && s.gate_misses == 5u && s.gate_fallbacks == 1u,
          "gate stats exact");
}

// ============================================================================
// Test 6: Shadow-verify fault injection (value, RNG, scope, wrong ret)
// ============================================================================

void test_shadow_verify() {
    static MockComp c;
    static MockScope sc(3u);
    static MockTypeSub sub;
    static MockTypeInfo ti;
    static MockSlotArray slots;
    static MockSection sec;
    static uintptr_t sec_arr[1];
    static MockDesign d;

    c = MockComp{};
    sc = MockScope(3u);
    c.set_weight_meta(0x3000u, 100, 1);
    sub = MockTypeSub{};
    ti = MockTypeInfo{};
    ti.set_sub(&sub);
    c.set_type_info(reinterpret_cast<uintptr_t>(&ti));
    slots = MockSlotArray{};
    sec = MockSection{};
    sec.set_slots(&slots, 1);
    sec_arr[0] = reinterpret_cast<uintptr_t>(&sec);
    d = MockDesign{};
    d.set_sections(sec_arr, 1);

    DesignMemoTestMockEnv env{};
    env.orig_design_at  = reinterpret_cast<void*>(&mock_work_design_at);
    env.orig_design_aux = reinterpret_cast<void*>(&mock_work_design_aux);
    env.orig_weight_at  = reinterpret_cast<void*>(&mock_orig_weight_at);
    env.orig_gate_at    = reinterpret_cast<void*>(&mock_orig_gate_at);
    env.p_global_rng    = &g_ctrl.rng_val;
    env.p_debug_byte    = &g_ctrl.debug_byte;
    env.skip_ret_check  = true;
    env.aux_enabled     = true;
    env.gate_enabled    = true;
    env.verify_limit    = UINT64_MAX;
    configure_design_memo_test_mock_env(&env);

    // 6a: Clean parity verify
    reset_design_memo_stats();
    g_ctrl = MockCtrl{};
    g_scope_work = []() {
        int64_t w = 0;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
        hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
        hk_gate_at(reinterpret_cast<uintptr_t>(&c), reinterpret_cast<uintptr_t>(&d), 1u, 2u, 3u, 0u);
        hk_gate_at(reinterpret_cast<uintptr_t>(&c), reinterpret_cast<uintptr_t>(&d), 1u, 2u, 3u, 0u);
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    auto s = get_design_memo_stats();
    check(s.weight_verify_checks == 1u && s.weight_verify_mismatches == 0u, "verify clean weight");
    check(s.gate_verify_checks == 1u && s.gate_verify_mismatches == 0u, "verify clean gate");

    // 6b: Injected weight value drift + RNG drift
    reset_design_memo_stats();
    g_ctrl = MockCtrl{};
    g_ctrl.flip_weight_on_call_n = true;
    g_ctrl.flip_weight_target = 2;
    g_scope_work = []() {
        int64_t w = 0;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
        g_ctrl.advance_rng_on_weight = true;
        int64_t* r = hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
        check(r == &w && w == 1177, "verify drift returns orig value via out_w");
        // Verify frame disabled after mismatch
        hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.weight_verify_mismatches == 1u && s.weight_verify_rng_diffs == 1u && s.weight_fallbacks == 1u,
          "verify caught weight value + rng drift and disabled frame");

    // 6c: Injected gate value + RNG drift
    reset_design_memo_stats();
    g_ctrl = MockCtrl{};
    g_ctrl.flip_gate_on_call_n = true;
    g_ctrl.flip_gate_target = 2;
    g_ctrl.advance_rng_on_gate = true;
    g_scope_work = []() {
        const uint8_t r0 = hk_gate_at(reinterpret_cast<uintptr_t>(&c), reinterpret_cast<uintptr_t>(&d), 1u, 2u, 3u, 0u);
        const uint8_t r1 = hk_gate_at(reinterpret_cast<uintptr_t>(&c), reinterpret_cast<uintptr_t>(&d), 1u, 2u, 3u, 0u);
        check(r1 == static_cast<uint8_t>(r0 ^ 1u), "verify gate returns orig on drift");
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.gate_verify_mismatches == 1u && s.gate_verify_rng_diffs == 1u, "verify caught gate value + rng drift");

    // 6d: Preserve the reference return value and the caller's output buffer.
    reset_design_memo_stats();
    g_ctrl = MockCtrl{};
    g_scope_work = []() {
        int64_t w = 0;
        hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
        g_ctrl.return_wrong_ptr = true;
        int64_t* r = hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
        check(r == &g_ctrl.dummy_out, "verify returns original pointer");
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.weight_verify_mismatches == 1u && s.weight_verify_ret_diffs == 1u, "verify caught wrong ret ptr");
    reset_design_memo_stats();
    g_ctrl = MockCtrl{};
    g_ctrl.advance_rng_on_weight = true;
    g_scope_work = []() {
        int64_t w = 0;
        for (int i=0; i<3; ++i)
            hk_weight_at(reinterpret_cast<uintptr_t>(&c), &w, reinterpret_cast<uintptr_t>(&sc));
    };
    hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
    s = get_design_memo_stats();
    check(s.weight_hits == 0 && s.weight_fallbacks == 2 && g_ctrl.rng_val == 103, "RNG on first evaluation prevents reuse");
}

// ============================================================================
// Test 7: Multi-thread isolation
// ============================================================================

void test_multithread_isolation() {
    g_ctrl = MockCtrl{};
    DesignMemoTestMockEnv env{};
    env.orig_design_at  = reinterpret_cast<void*>(&mock_work_design_at);
    env.orig_design_aux = reinterpret_cast<void*>(&mock_work_design_aux);
    env.orig_weight_at  = reinterpret_cast<void*>(&mock_orig_weight_at);
    env.orig_gate_at    = reinterpret_cast<void*>(&mock_orig_gate_at);
    env.p_global_rng    = &g_ctrl.rng_val;
    env.p_debug_byte    = &g_ctrl.debug_byte;
    env.skip_ret_check  = true;
    env.aux_enabled     = true;
    env.gate_enabled    = false;
    configure_design_memo_test_mock_env(&env);
    reset_design_memo_stats();

    static MockComp shared_c;
    shared_c = MockComp{};
    shared_c.set_weight_meta(0x5000u, 10, 1);

    std::atomic<int> ok_count{0};
    auto worker = [&](int64_t bias) {
        t_local_weight_offset = bias;
        MockScope sc(static_cast<uint32_t>(bias == 0 ? 1u : 2u));
        g_scope_work = nullptr; // unused; run inline via custom trampoline? Use thread-local via lambda ptr!
        static thread_local MockScope* t_sc = nullptr;
        static thread_local int64_t t_expected = 0;
        static thread_local bool t_ok = true;
        t_sc = &sc;
        t_expected = 10 + static_cast<int64_t>(bias == 0 ? 1 : 2) * 100 + bias;
        t_ok = true;
        g_scope_work = []() {
            int64_t w = 0;
            for (int i = 0; i < 64; ++i) {
                hk_weight_at(reinterpret_cast<uintptr_t>(&shared_c), &w, reinterpret_cast<uintptr_t>(t_sc));
                if (w != t_expected) {
                    t_ok = false;
                }
            }
        };
        hk_design_at(nullptr, nullptr, nullptr, nullptr, 0u);
        if (t_ok) {
            ok_count.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::thread t1(worker, 0);
    std::thread t2(worker, 5000);
    t1.join();
    t2.join();
    check(ok_count.load() == 2, "multithread TLS isolation ok");
    const auto s = get_design_memo_stats();
    check(s.weight_hits == 126u && s.weight_misses == 2u, "multithread hit/miss exact");
}

// ============================================================================
// Test 8: Shutdown summary formatting & JSON emission
// ============================================================================

void test_summary_and_json() {
    DesignMemoStatsSnapshot snap{};
    snap.enabled = true;
    snap.installed = true;
    snap.aux_enabled = true;
    snap.gate_enabled = true;
    snap.design_at_calls = 45;
    snap.design_aux_calls = 120;
    snap.weight_calls = 800000;
    snap.weight_hits = 769000;
    snap.design_at_weight_hits = 500000;
    snap.design_aux_weight_hits = 269000;
    snap.weight_misses = 31000;
    snap.gate_calls = 720000;
    snap.gate_hits = 350000;
    snap.weight_verify_checks = 769000;

    char summary[768]{};
    const size_t n = format_design_memo_shutdown_summary(summary, sizeof(summary), snap);
    check(n > 0u && n < 512u, "shutdown summary fits log buffer");
    check(std::strstr(summary, "[opt_design_memo] shutdown:") != nullptr, "shutdown prefix");
    check(std::strstr(summary, "w_hits=769000(at=500000,aux=269000)") != nullptr, "shutdown hits");

    char json[2048]{};
    size_t pos = 0;
    append_opt_design_memo_json(json, sizeof(json), &pos);
    check(pos > 10u && json[0] == '{' && json[pos - 1u] == '}', "json object framed");
    check(std::strstr(json, "\"weight_hits\":") != nullptr, "json has weight_hits");
    check(std::strstr(json, "\"gate_verify_mismatches\":") != nullptr, "json has gate_verify_mismatches");
}

} // namespace

int main() {
    test_helpers();
    test_default_off_and_ini();
    test_live_pe64();
    test_weight_memo();
    test_gate_memo();
    test_shadow_verify();
    test_multithread_isolation();
    test_summary_and_json();

    shutdown_opt_design_memo(false);
    configure_design_memo_test_mock_env(nullptr);

    std::printf("test_design_memo: %d PASS, %d FAIL\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
