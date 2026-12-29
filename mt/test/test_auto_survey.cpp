#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../src/config.h"
#include "../src/hook.h"
#include "../src/opt_auto_survey.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>

namespace {

int g_pass = 0;
int g_fail = 0;

void check_cond(bool cond, const char* msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s\n", msg);
    }
}

// ============================================================================
// Test 1: PE64 .pdata, 12B Prologue, Stolen-Byte & Zero RVA Overlap Check
// ============================================================================

constexpr uint32_t kExpectedV462Timestamp = 0x6B12A621u;

std::wstring discover_v462_exe_path() {
    wchar_t env_buf[MAX_PATH] = {};
    for (const wchar_t* ev : { L"STELLARIS_V462_EXE", L"STELLARIS_EXE" }) {
        const DWORD n = GetEnvironmentVariableW(ev, env_buf, MAX_PATH);
        if (n > 0u && n < MAX_PATH && GetFileAttributesW(env_buf) != INVALID_FILE_ATTRIBUTES) {
            return std::wstring(env_buf);
        }
    }
    const wchar_t* candidates[] = {
        L"D:\\SteamLibrary\\steamapps\\common\\Stellaris_4.6.2\\stellaris.exe",
        L"D:\\SteamLibrary\\steamapps\\common\\Stellaris\\stellaris.exe",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Stellaris_4.6.2\\stellaris.exe",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Stellaris\\stellaris.exe",
    };
    for (const wchar_t* p : candidates) {
        if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) {
            return std::wstring(p);
        }
    }
    return {};
}

const uint8_t* rva_to_file_ptr(
    const uint8_t*              base,
    size_t                      file_size,
    const IMAGE_SECTION_HEADER* secs,
    uint16_t                    num_secs,
    uint32_t                    rva,
    size_t                      need_len)
{
    for (uint16_t i = 0; i < num_secs; ++i) {
        const uint32_t va   = secs[i].VirtualAddress;
        const uint32_t span = (std::max)(secs[i].Misc.VirtualSize, secs[i].SizeOfRawData);
        if (rva >= va && rva < va + span) {
            const uint32_t delta = rva - va;
            if (delta < secs[i].SizeOfRawData &&
                static_cast<size_t>(secs[i].PointerToRawData) + delta + need_len <= file_size)
            {
                return base + secs[i].PointerToRawData + delta;
            }
            return nullptr;
        }
    }
    return nullptr;
}

void test_pe64_signatures_and_overlap() {
    std::printf("\n[Test 1] PE64 .pdata, 12B Prologue, Stolen-Byte & Cross-Module RVA Overlap\n");

    const mts::auto_survey::AutoSurveyVerifyEntry* table = nullptr;
    const size_t count = mts::auto_survey::get_auto_survey_verify_table(&table);
    check_cond(table != nullptr && count == 3u, "auto_survey verify table exposes 3 detour sites");

    // Existing v4.6.2 Stage 8B, S4, S5, S7I, and dllmain probe RVAs (must have zero overlap)
    const uint32_t forbidden_rvas[] = {
        0x00d82a30u, 0x00d80ba0u, 0x00d813e0u, 0x00d81680u, 0x00e10e30u, 0x00da6560u,
        0x00d7f150u, 0x0060e050u, 0x004a83b0u, 0x00c68500u,
        0x002ee290u, 0x002ef750u, 0x003015a0u, 0x002f9ac0u, 0x002fe420u, 0x002ffd60u,
        0x002d26e0u, 0x007c2070u, 0x002e8420u, 0x0035c6f0u,
        // Helpers that must NEVER be hooked
        0x007e0700u, 0x00df1640u, 0x00df1c90u, 0x001ca680u,
        0x00f2b460u, 0x00ebc460u, 0x0063d260u, 0x0063dab0u,
    };
    bool any_overlap = false;
    for (size_t i = 0; i < count; ++i) {
        check_cond(!table[i].is_code_patch && table[i].len == 12u, "Verify entry is 12B detour");
        for (size_t j = i + 1; j < count; ++j) {
            if (table[i].rva + 16u > table[j].rva && table[j].rva + 16u > table[i].rva) {
                any_overlap = true;
            }
        }
        for (uint32_t frva : forbidden_rvas) {
            if (table[i].rva + 16u > frva && frva + 16u > table[i].rva) {
                any_overlap = true;
            }
        }
    }
    check_cond(!any_overlap, "Zero pairwise or cross-module RVA overlap across all 3 detour sites");

    const std::wstring exe_path = discover_v462_exe_path();
    if (exe_path.empty()) {
        std::printf("  [SKIP] Local v4.6.2 stellaris.exe not accessible; skipping live PE64 cross-check.\n");
        return;
    }

    HANDLE hf = CreateFileW(exe_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        std::printf("  [SKIP] Could not open stellaris.exe; skipping live PE64 cross-check.\n");
        return;
    }

    LARGE_INTEGER fsz{};
    GetFileSizeEx(hf, &fsz);
    const size_t file_size = static_cast<size_t>(fsz.QuadPart);
    HANDLE hmap = CreateFileMappingW(hf, nullptr, PAGE_READONLY, 0, 0, nullptr);
    const uint8_t* raw = hmap ? static_cast<const uint8_t*>(MapViewOfFile(hmap, FILE_MAP_READ, 0, 0, 0)) : nullptr;

    if (raw != nullptr && file_size > 0x1000u) {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(raw);
        const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS64*>(raw + dos->e_lfanew);
        if (nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.TimeDateStamp == kExpectedV462Timestamp) {
            check_cond(true, "stellaris.exe TimeDateStamp matches v4.6.2 (0x6b12a621)");
            const IMAGE_SECTION_HEADER* secs = IMAGE_FIRST_SECTION(nt);
            const uint16_t num_secs = nt->FileHeader.NumberOfSections;
            const auto& pdata_dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
            const uint8_t* pdata_raw = rva_to_file_ptr(raw, file_size, secs, num_secs, pdata_dir.VirtualAddress, pdata_dir.Size);
            check_cond(pdata_raw != nullptr, ".pdata directory mapped");

            auto has_pdata = [&](uint32_t rva) -> bool {
                if (!pdata_raw) return false;
                for (uint32_t off = 0; off + 12u <= pdata_dir.Size; off += 12u) {
                    uint32_t begin_rva = 0;
                    std::memcpy(&begin_rva, pdata_raw + off, sizeof(uint32_t));
                    if (begin_rva == rva) return true;
                }
                return false;
            };

            for (size_t i = 0; i < count; ++i) {
                const auto& e = table[i];
                const uint8_t* code = rva_to_file_ptr(raw, file_size, secs, num_secs, e.rva, 32u);
                char msg[160]{};
                std::snprintf(msg, sizeof(msg), "%s (0x%08x) mapped & .pdata BeginAddress", e.name, e.rva);
                check_cond(code != nullptr && has_pdata(e.rva), msg);
                if (!code) continue;

                std::snprintf(msg, sizeof(msg), "%s (0x%08x) 12B prologue matches PE64", e.name, e.rva);
                check_cond(std::memcmp(code, e.expected_bytes, e.len) == 0, msg);

                size_t stolen = 0u;
                bool bad = false;
                while (stolen < 5u) {
                    const mts::DecodedInsn di = mts::decode_x64_insn(code + stolen, 32u - stolen);
                    if (!di.valid || di.len == 0u || di.is_short_br || di.is_ret || di.is_rel32_br || di.is_rip_rel) {
                        bad = true;
                        break;
                    }
                    stolen += di.len;
                }
                std::snprintf(msg, sizeof(msg), "%s (0x%08x) stolen_5B=%zu branch/ret/RIP-free", e.name, e.rva, stolen);
                check_cond(!bad && stolen == 5u, msg);
            }
        } else {
            std::printf("  [SKIP] Local stellaris.exe timestamp mismatch; skipping live PE64 cross-check.\n");
        }
    }
    if (raw) UnmapViewOfFile(raw);
    if (hmap) CloseHandle(hmap);
    CloseHandle(hf);
}

// ============================================================================
// Mock Engine Model for Hermetic Functional, Recursion, Verify & Concurrency Tests
// ============================================================================

struct MockCountry {
    uint32_t id = 0;
    uint32_t design_handles[16]{}; // indexed by kind
};

struct MockDesignRef {
    uint8_t  pad[0x10]{};
    uint32_t handle = 0;
};

struct MockTarget {
    const uintptr_t* vtbl = nullptr;
    uint32_t id = 0;
    bool rule_7d = false;
    bool rule_7e = false;
    bool rule_7f = false;
    bool rule_obs9 = false;
    bool planet_extra_ok = true;
    bool mutate_ship_in_e8 = false;
    bool bump_rng_in_e8 = false;
    bool bump_rng_in_rules = false;
    bool force_orig_mismatch = false;
    bool force_station_mismatch = false;
};

struct MockCallCounts {
    std::atomic<uint64_t> get_best_design{0};
    std::atomic<uint64_t> ship_ctor{0};
    std::atomic<uint64_t> ship_init_design{0};
    std::atomic<uint64_t> ship_dtor{0};
    std::atomic<uint64_t> vt_e8_planet{0};
    std::atomic<uint64_t> vt_e8_orbital{0};
    std::atomic<uint64_t> vt_e8_custom{0};
    std::atomic<uint64_t> orig_outer{0};
    std::atomic<uint64_t> orig_inner{0};
    std::atomic<uint64_t> orig_rules{0};
    std::atomic<uint64_t> rule_7d{0};
    std::atomic<uint64_t> rule_7e{0};
    std::atomic<uint64_t> rule_7f{0};
    std::atomic<uint64_t> rule_obs9{0};
    std::atomic<uint64_t> bad_layout{0};
    std::atomic<uint64_t> bad_self_ptr{0};
    std::atomic<uint64_t> bad_arg_order{0};
};

MockCallCounts g_mock{};
uintptr_t      g_vtbl_init_token  = 0x1111222233334444ULL;
uintptr_t      g_vtbl_final_token = 0x5555666677778888ULL;
uintptr_t      g_field_520_val    = 0x0000DEAD0000BEEFULL;
void*          g_game_rules_mgr   = reinterpret_cast<void*>(0x0000CAFE0000BABEULL);
uint8_t        g_debug_byte       = 0u;
uint32_t       g_rng_count        = 42u;
bool           g_return_null_design = false;

thread_local MockDesignRef g_tls_design_ref{};
thread_local std::vector<MockTarget*>* g_tls_plan_targets = nullptr;
thread_local std::vector<uint8_t>*     g_tls_plan_kinds   = nullptr;
thread_local std::vector<uint8_t>*     g_tls_results      = nullptr;
thread_local bool                      g_tls_nested_once  = false;
thread_local MockCountry*              g_tls_nested_country = nullptr;
thread_local void*                     g_tls_tooltip_arg  = nullptr;

uint8_t __fastcall mock_planet_vt_e8(void* target_iface, void* country, void* temp_ship, void* out_tooltip);
uint8_t __fastcall mock_orbital_vt_e8(void* target_iface, void* country, void* temp_ship, void* out_tooltip);
uint8_t __fastcall mock_custom_vt_e8(void* target_iface, void* country, void* temp_ship, void* out_tooltip);

uintptr_t g_planet_vtbl[32]{};
uintptr_t g_orbital_vtbl[32]{};
uintptr_t g_custom_vtbl[32]{};

void init_mock_vtables() {
    g_planet_vtbl[29]  = reinterpret_cast<uintptr_t>(&mock_planet_vt_e8);
    g_orbital_vtbl[29] = reinterpret_cast<uintptr_t>(&mock_orbital_vt_e8);
    g_custom_vtbl[29]  = reinterpret_cast<uintptr_t>(&mock_custom_vt_e8);
}

const void* __fastcall mock_get_best_design(void* country, uint8_t kind, uint8_t unused_r8b, void* target_iface) {
    (void)unused_r8b;
    (void)target_iface;
    ++g_mock.get_best_design;
    if (g_return_null_design) {
        return nullptr;
    }
    const auto* c = static_cast<const MockCountry*>(country);
    g_tls_design_ref.handle = (kind < 16u) ? c->design_handles[kind] : 0u;
    return &g_tls_design_ref;
}

void* __fastcall mock_temp_ship_ctor(void* ship_sub_10) {
    ++g_mock.ship_ctor;
    auto* sb = static_cast<uint8_t*>(ship_sub_10);
    // Mimic 0x00df1640 self-referential CPdxHybridArray inline buffer pointers
    *reinterpret_cast<uintptr_t*>(sb + 0x3b0u) = reinterpret_cast<uintptr_t>(sb + 0x3c0u);
    *reinterpret_cast<uintptr_t*>(sb + 0x3d8u) = reinterpret_cast<uintptr_t>(sb + 0x3e8u);
    *reinterpret_cast<uint32_t*>(sb + 0x458u)  = 0xA1B2C3D4u;
    return ship_sub_10;
}

void __fastcall mock_temp_ship_init_design(void* temp_ship) {
    ++g_mock.ship_init_design;
    auto* sb = static_cast<uint8_t*>(temp_ship);
    if (*reinterpret_cast<uintptr_t*>(sb + 0x000u) != g_vtbl_final_token ||
        *reinterpret_cast<uint64_t*>(sb + 0x008u)  != 0u ||
        *reinterpret_cast<uintptr_t*>(sb + 0x520u) != g_field_520_val ||
        *reinterpret_cast<uint64_t*>(sb + 0x528u)  != 0u ||
        *reinterpret_cast<uint32_t*>(sb + 0x534u)  != 0xFFFFFFFFu) {
        ++g_mock.bad_layout;
    }
    const uint32_t dh = *reinterpret_cast<const uint32_t*>(sb + 0x530u);
    sb[0x468u] = static_cast<uint8_t>(dh & 0xFFu); // encode kind in [temp_ship + 0x468]
    *reinterpret_cast<uint32_t*>(sb + 0x400u) = dh;
}

void __fastcall mock_temp_ship_dtor(void* ship_sub_10) {
    ++g_mock.ship_dtor;
    const auto* sb = static_cast<const uint8_t*>(ship_sub_10);
    if (*reinterpret_cast<const uintptr_t*>(sb + 0x3b0u) != reinterpret_cast<uintptr_t>(sb + 0x3c0u) ||
        *reinterpret_cast<const uintptr_t*>(sb + 0x3d8u) != reinterpret_cast<uintptr_t>(sb + 0x3e8u)) {
        ++g_mock.bad_self_ptr;
    }
}

uint8_t __fastcall mock_rule_check_id(void* mgr, int32_t rule_id, void* country, void* target_iface, void* out_tooltip) {
    if (mgr != g_game_rules_mgr || out_tooltip != nullptr) {
        ++g_mock.bad_arg_order;
    }
    (void)country;
    const auto* t = static_cast<const MockTarget*>(target_iface);
    if (t->bump_rng_in_rules) {
        ++g_rng_count;
    }
    if (rule_id == 0x7d) {
        ++g_mock.rule_7d;
        return t->rule_7d ? 1u : 0u;
    }
    if (rule_id == 0x7e) {
        ++g_mock.rule_7e;
        return t->rule_7e ? 1u : 0u;
    }
    if (rule_id == 0x7f) {
        ++g_mock.rule_7f;
        return t->rule_7f ? 1u : 0u;
    }
    ++g_mock.bad_arg_order;
    return 0u;
}

uint8_t __fastcall mock_rule_check_obs9(void* mgr, void* country, void* target_iface, void* out_tooltip) {
    if (mgr != g_game_rules_mgr || out_tooltip != nullptr) {
        ++g_mock.bad_arg_order;
    }
    // Verify country is valid MockCountry (not swapped with MockTarget!)
    const auto* c = static_cast<const MockCountry*>(country);
    const auto* t = static_cast<const MockTarget*>(target_iface);
    if (c->id < 1000u || t->id >= 1000u) {
        ++g_mock.bad_arg_order;
    }
    ++g_mock.rule_obs9;
    return t->rule_obs9 ? 1u : 0u;
}

uint8_t __fastcall mock_orig_game_rules_can_build(void* target_iface, void* country, uint8_t kind, void* out_tooltip) {
    ++g_mock.orig_rules;
    const auto* t = static_cast<const MockTarget*>(target_iface);
    if (g_debug_byte != 0u || out_tooltip != nullptr) {
        // Non-fast path simulation
        return t->rule_7d && ((kind == 5 && t->rule_7e) || (kind == 6 && t->rule_7f) || (kind == 9 && t->rule_obs9)) ? 1u : 0u;
    }
    if (!mock_rule_check_id(g_game_rules_mgr, 0x7d, country, target_iface, nullptr)) {
        return 0u;
    }
    uint8_t r = 0u;
    if (kind == 5u) r = mock_rule_check_id(g_game_rules_mgr, 0x7e, country, target_iface, nullptr);
    else if (kind == 6u) r = mock_rule_check_id(g_game_rules_mgr, 0x7f, country, target_iface, nullptr);
    else if (kind == 9u) r = mock_rule_check_obs9(g_game_rules_mgr, country, target_iface, nullptr);
    else r = 1u;
    if (t->force_orig_mismatch) r ^= 1u;
    return r;
}

uint8_t eval_mock_e8_common(void* target_iface, void* country, void* temp_ship, void* out_tooltip, bool is_planet) {
    auto* t  = static_cast<MockTarget*>(target_iface);
    auto* sb = static_cast<uint8_t*>(temp_ship);
    const auto* c = static_cast<const MockCountry*>(country);

    // Check self-referential inline buffer pointers inside temp_ship + 0x10
    const uint8_t* sub = sb + 0x10u;
    if (*reinterpret_cast<const uintptr_t*>(sub + 0x3b0u) != reinterpret_cast<uintptr_t>(sub + 0x3c0u) ||
        *reinterpret_cast<const uintptr_t*>(sub + 0x3d8u) != reinterpret_cast<uintptr_t>(sub + 0x3e8u)) {
        ++g_mock.bad_self_ptr;
    }

    const uint8_t kind = sb[0x468u];
    if (*reinterpret_cast<const uint32_t*>(sb + 0x530u) != c->design_handles[kind]) {
        ++g_mock.bad_layout;
    }

    if (t->mutate_ship_in_e8) {
        sb[0x200u] ^= 0x5Au;
    }
    if (t->bump_rng_in_e8) {
        ++g_rng_count;
    }

    if (is_planet && !t->planet_extra_ok) {
        return 0u;
    }
    return mts::auto_survey::hk_game_rules_can_build_station(target_iface, country, kind, out_tooltip);
}

uint8_t __fastcall mock_planet_vt_e8(void* target_iface, void* country, void* temp_ship, void* out_tooltip) {
    ++g_mock.vt_e8_planet;
    return eval_mock_e8_common(target_iface, country, temp_ship, out_tooltip, true);
}

uint8_t __fastcall mock_orbital_vt_e8(void* target_iface, void* country, void* temp_ship, void* out_tooltip) {
    ++g_mock.vt_e8_orbital;
    return eval_mock_e8_common(target_iface, country, temp_ship, out_tooltip, false);
}

uint8_t __fastcall mock_custom_vt_e8(void* target_iface, void* country, void* temp_ship, void* out_tooltip) {
    ++g_mock.vt_e8_custom;
    return eval_mock_e8_common(target_iface, country, temp_ship, out_tooltip, false);
}

uint8_t __fastcall mock_orig_can_build_station(void* target_iface, void* country, uint8_t kind, void* out_tooltip) {
    ++g_mock.orig_inner;
    const void* dr = mock_get_best_design(country, kind, kind, target_iface);
    if (!dr) return 0u;
    const uint32_t dh = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(dr) + 0x10u);

    alignas(16) uint8_t sb[0x540]{};
    *reinterpret_cast<uintptr_t*>(sb + 0x000u) = g_vtbl_init_token;
    *reinterpret_cast<uint64_t*>(sb + 0x008u)  = 0u;
    mock_temp_ship_ctor(sb + 0x010u);
    *reinterpret_cast<uintptr_t*>(sb + 0x520u) = g_field_520_val;
    *reinterpret_cast<uint64_t*>(sb + 0x528u)  = 0u;
    *reinterpret_cast<uintptr_t*>(sb + 0x000u) = g_vtbl_final_token;
    *reinterpret_cast<uint32_t*>(sb + 0x530u)  = dh;
    *reinterpret_cast<uint32_t*>(sb + 0x534u)  = 0xFFFFFFFFu;
    mock_temp_ship_init_design(sb);

    const auto* t = static_cast<const MockTarget*>(target_iface);
    using FnE8 = uint8_t (__fastcall*)(void*, void*, void*, void*);
    const uint8_t res = reinterpret_cast<FnE8>(t->vtbl[29])(target_iface, country, sb, out_tooltip);
    mock_temp_ship_dtor(sb + 0x010u);
    return t->force_station_mismatch ? static_cast<uint8_t>(res ^ 1u) : res;
}

void* __fastcall mock_orig_find_auto_survey(void* country, void* fleet, uint8_t b7, uint8_t b8, uint8_t b9) {
    (void)fleet; (void)b7; (void)b8; (void)b9;
    ++g_mock.orig_outer;

    if (g_tls_nested_once) {
        g_tls_nested_once = false;
        MockTarget inner_t{ g_planet_vtbl, 99u, true, true, false, false, true };
        mts::auto_survey::hk_find_auto_survey_order(g_tls_nested_country, nullptr, 1u, 1u, 1u);
        (void)inner_t;
    }

    if (g_tls_plan_targets && g_tls_plan_kinds && g_tls_results) {
        const size_t n = g_tls_plan_targets->size();
        for (size_t i = 0; i < n; ++i) {
            MockTarget* t = (*g_tls_plan_targets)[i];
            const uint8_t k = (*g_tls_plan_kinds)[i];
            const uint8_t r = mts::auto_survey::hk_can_build_station_around(t, country, k, g_tls_tooltip_arg);
            g_tls_results->push_back(r);
        }
    }
    return reinterpret_cast<void*>(0x12345678ULL);
}

void install_mock_env(bool cache_on, bool rules_cache_on, bool probe_on, uint64_t verify_limit) {
    g_mock.get_best_design = 0; g_mock.ship_ctor = 0; g_mock.ship_init_design = 0; g_mock.ship_dtor = 0;
    g_mock.vt_e8_planet = 0; g_mock.vt_e8_orbital = 0; g_mock.vt_e8_custom = 0;
    g_mock.orig_outer = 0; g_mock.orig_inner = 0; g_mock.orig_rules = 0;
    g_mock.rule_7d = 0; g_mock.rule_7e = 0; g_mock.rule_7f = 0; g_mock.rule_obs9 = 0;
    g_mock.bad_layout = 0; g_mock.bad_self_ptr = 0; g_mock.bad_arg_order = 0;
    g_debug_byte = 0u;
    g_rng_count = 42u;
    g_return_null_design = false;

    mts::auto_survey::AutoSurveyTestMockEnv env{};
    env.orig_find_auto_survey     = reinterpret_cast<void*>(&mock_orig_find_auto_survey);
    env.orig_can_build_station    = reinterpret_cast<void*>(&mock_orig_can_build_station);
    env.orig_game_rules_can_build = reinterpret_cast<void*>(&mock_orig_game_rules_can_build);
    env.fn_get_best_design        = reinterpret_cast<void*>(&mock_get_best_design);
    env.fn_temp_ship_ctor         = reinterpret_cast<void*>(&mock_temp_ship_ctor);
    env.fn_temp_ship_init_design  = reinterpret_cast<void*>(&mock_temp_ship_init_design);
    env.fn_temp_ship_dtor         = reinterpret_cast<void*>(&mock_temp_ship_dtor);
    env.fn_game_rules_check_id    = reinterpret_cast<void*>(&mock_rule_check_id);
    env.fn_game_rules_check_obs9  = reinterpret_cast<void*>(&mock_rule_check_obs9);
    env.va_vtbl_temp_ship_init    = g_vtbl_init_token;
    env.va_vtbl_temp_ship_final   = g_vtbl_final_token;
    env.va_planet_can_build_e8    = g_planet_vtbl[29];
    env.va_orbital_can_build_e8   = g_orbital_vtbl[29];
    env.p_game_rules_mgr          = &g_game_rules_mgr;
    env.p_temp_ship_field_520     = &g_field_520_val;
    env.p_global_rng_count        = &g_rng_count;
    env.p_game_rules_debug_byte   = &g_debug_byte;
    env.cache_enabled             = cache_on;
    env.rules_cache_enabled       = rules_cache_on;
    env.probe_enabled             = probe_on;
    env.verify_limit              = verify_limit;
    mts::auto_survey::configure_auto_survey_test_mock_env(&env);
    mts::auto_survey::reset_auto_survey_stats();
}

void build_test_workload(
    std::vector<MockTarget>&  targets,
    std::vector<MockTarget*>& plan_targets,
    std::vector<uint8_t>&     plan_kinds)
{
    targets.clear();
    plan_targets.clear();
    plan_kinds.clear();
    targets.reserve(100);
    for (uint32_t i = 0; i < 100u; ++i) {
        MockTarget t{};
        t.vtbl            = (i % 7u == 0u) ? g_orbital_vtbl : g_planet_vtbl;
        t.id              = i + 1u;
        t.rule_7d         = (i % 3u != 0u); // 1/3 fail 0x7d immediately
        t.rule_7e         = (i % 11u == 0u);
        t.rule_7f         = (i % 13u == 0u);
        t.rule_obs9       = (i % 5u == 0u);
        t.planet_extra_ok = (i % 17u != 0u);
        targets.push_back(t);
    }
    for (auto& t : targets) {
        for (uint8_t k : { static_cast<uint8_t>(5u), static_cast<uint8_t>(6u), static_cast<uint8_t>(9u) }) {
            plan_targets.push_back(&t);
            plan_kinds.push_back(k);
        }
    }
}

void test_parity_and_reuse_counts() {
    std::printf("\n[Test 2] Bit-Exact Parity, Temp-Ship Reuse (300->3) & 0x7d 1-Entry Cache\n");

    MockCountry country{};
    country.id = 1001u;
    country.design_handles[5] = 0x1005u;
    country.design_handles[6] = 0x2006u;
    country.design_handles[9] = 0x3009u;

    std::vector<MockTarget>  targets;
    std::vector<MockTarget*> plan_targets;
    std::vector<uint8_t>     plan_kinds;
    build_test_workload(targets, plan_targets, plan_kinds);

    // Baseline (cache=false, rules_cache=false)
    std::vector<uint8_t> ref_out;
    install_mock_env(false, false, true, 0u);
    g_tls_plan_targets = &plan_targets;
    g_tls_plan_kinds   = &plan_kinds;
    g_tls_results      = &ref_out;
    g_tls_tooltip_arg  = nullptr;
    mts::auto_survey::hk_find_auto_survey_order(&country, nullptr, 1u, 1u, 1u);
    const uint64_t ref_design_calls = g_mock.get_best_design.load();
    const uint64_t ref_ctor_calls   = g_mock.ship_ctor.load();
    const uint64_t ref_7d_calls     = g_mock.rule_7d.load();
    check_cond(ref_out.size() == 300u, "Baseline produced 300 target/kind verdicts");
    check_cond(ref_design_calls == 300u && ref_ctor_calls == 300u, "Baseline constructs temp_ship 300x");

    // Optimized (cache=true, rules_cache=true, probe=true, verify=all)
    std::vector<uint8_t> opt_out;
    install_mock_env(true, true, true, UINT64_MAX);
    g_tls_results = &opt_out;
    mts::auto_survey::hk_find_auto_survey_order(&country, nullptr, 1u, 1u, 1u);
    const auto st = mts::auto_survey::get_auto_survey_stats();

    check_cond(opt_out == ref_out, "Optimized verdicts match baseline bit-for-bit across all 300 checks");
    check_cond(g_mock.bad_layout == 0u, "Zero temp_ship layout errors");
    check_cond(g_mock.bad_self_ptr == 0u, "Zero self-referential inline buffer pointer errors");
    check_cond(g_mock.bad_arg_order == 0u, "Zero GameRules argument-order errors (incl. 0x0063dab0 obs9)");
    check_cond(st.inner_cache_misses == 3u && st.inner_cache_hits == 297u, "300 checks -> 3 misses (kinds 5/6/9), 297 hits");
    check_cond(st.inner_dtor_calls == 3u, "Exactly 3 in-place temp_ship destructors run on scope exit");
    check_cond(st.rules_7d_evals < ref_7d_calls && st.rules_7d_false_skips > 0u && st.rules_7d_true_hits > 0u,
               "1-entry 0x7d cache eliminates both false-repeat and true-repeat rule_7d evaluations");
    check_cond(st.verify_checks > 0u && st.verify_mismatches == 0u &&
               st.verify_ship_byte_diffs == 0u && st.verify_rng_diffs == 0u,
               "Shadow verifier reports 0 mismatches, 0 ship byte diffs, 0 RNG diffs");
    check_cond(st.outer_total_ms >= 0.0 && st.inner_total_ms >= 0.0, "Probe QPC timing totals valid");

    // Verify clean JSON emission
    char json[1024]{};
    size_t pos = 0;
    mts::auto_survey::append_opt_auto_survey_json(json, sizeof(json), &pos);
    check_cond(pos > 0u && json[0] == '{' && json[pos - 1] == '}' &&
               std::strstr(json, "\"verify_mismatches\": 0") != nullptr &&
               std::strstr(json, "\"inner_cache_hits\": 297") != nullptr,
               "JSON telemetry output well-formed and accurate");

    // Verify shutdown summary log formatting (both probe_enabled=true and probe_enabled=false)
    char sum_probe[768]{};
    const size_t n_probe = mts::auto_survey::format_auto_survey_shutdown_summary(sum_probe, sizeof(sum_probe), st);
    check_cond(n_probe > 0u &&
               std::strstr(sum_probe, "outer_calls=1") != nullptr &&
               std::strstr(sum_probe, "inner_calls=300") != nullptr &&
               std::strstr(sum_probe, "inner_cache_hits=297") != nullptr &&
               std::strstr(sum_probe, "inner_cache_misses=3") != nullptr &&
               std::strstr(sum_probe, "inner_fallbacks=0") != nullptr &&
               std::strstr(sum_probe, "inner_dtor_calls=3") != nullptr &&
               std::strstr(sum_probe, "rules_calls=") != nullptr &&
               std::strstr(sum_probe, "rules_7d_evals=") != nullptr &&
               std::strstr(sum_probe, "rules_7d_false_skips=") != nullptr &&
               std::strstr(sum_probe, "rules_7d_true_hits=") != nullptr &&
               std::strstr(sum_probe, "rules_fallbacks=0") != nullptr &&
               std::strstr(sum_probe, "verify_checks=") != nullptr &&
               std::strstr(sum_probe, "verify_mismatches=0") != nullptr &&
               std::strstr(sum_probe, "verify_ship_byte_diffs=0") != nullptr &&
               std::strstr(sum_probe, "verify_rng_diffs=0") != nullptr &&
               std::strstr(sum_probe, "outer_total_ms=") != nullptr &&
               std::strstr(sum_probe, "inner_total_ms=") != nullptr &&
               std::strstr(sum_probe, "ship_build_ms=") != nullptr &&
               std::strstr(sum_probe, "vt_e8_ms=") != nullptr &&
               std::strstr(sum_probe, "rules_7d_ms=") != nullptr &&
               std::strstr(sum_probe, "rules_rest_ms=") != nullptr,
               "Shutdown summary log includes all counters and QPC ms totals when probe_enabled=true");

    auto st_noprobe = st;
    st_noprobe.probe_enabled = false;
    char sum_noprobe[768]{};
    const size_t n_noprobe = mts::auto_survey::format_auto_survey_shutdown_summary(sum_noprobe, sizeof(sum_noprobe), st_noprobe);
    check_cond(n_noprobe > 0u &&
               std::strstr(sum_noprobe, "inner_cache_hits=297") != nullptr &&
               std::strstr(sum_noprobe, "outer_total_ms=") == nullptr,
               "Shutdown summary log omits QPC ms totals when probe_enabled=false");

    // Cleanly reset TLS plan pointers
    g_tls_plan_targets = nullptr;
    g_tls_plan_kinds   = nullptr;
    g_tls_results      = nullptr;
}

void test_fallback_edges_and_recursion() {
    std::printf("\n[Test 3] Fallback Edge Cases & Nested Scope Recursion\n");

    MockCountry c1{ 1001u, {} };
    MockCountry c2{ 1002u, {} };
    c1.design_handles[5] = 0x105u; c1.design_handles[6] = 0x106u; c1.design_handles[9] = 0x109u;
    c2.design_handles[5] = 0x205u; c2.design_handles[6] = 0x206u; c2.design_handles[9] = 0x209u;

    MockTarget planet{ g_planet_vtbl, 1u, true, true, false, false, true };
    MockTarget custom{ g_custom_vtbl, 2u, true, true, false, false, true };

    install_mock_env(true, true, false, 0u);

    // 1. Outside scope (depth == 0)
    mts::auto_survey::hk_can_build_station_around(&planet, &c1, 5u, nullptr);
    check_cond(g_mock.orig_inner == 1u, "Outside 0x00e0f040 scope falls back to orig_can_build_station");

    // 2. Non-null tooltip, wrong country, kind=10 (starbase), custom vt[29], null design, debug_byte=1
    std::vector<MockTarget*> pts = { &planet, &planet, &planet, &custom };
    std::vector<uint8_t>     ks  = { 5u,      10u,     5u,      5u };
    std::vector<uint8_t>     out;
    g_tls_plan_targets = &pts;
    g_tls_plan_kinds   = &ks;
    g_tls_results      = &out;

    g_tls_tooltip_arg = reinterpret_cast<void*>(0x1234ULL);
    mts::auto_survey::hk_find_auto_survey_order(&c1, nullptr, 1u, 1u, 1u);
    auto st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.inner_fallbacks == 4u && st.inner_cache_hits == 0u && st.inner_cache_misses == 0u,
               "Non-null out_tooltip always falls back without caching");

    // Country mismatch + kind=10 + custom vt[29]
    install_mock_env(true, true, false, 0u);
    g_tls_tooltip_arg = nullptr;
    out.clear();
    pts = { &planet, &custom };
    ks  = { 10u,     5u };
    mts::auto_survey::hk_find_auto_survey_order(&c1, nullptr, 1u, 1u, 1u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.inner_fallbacks == 2u && st.inner_cache_misses == 0u,
               "kind=10 and unknown vt[29] fall back cleanly");

    // Debug byte non-zero disables rules fast-path
    install_mock_env(true, true, false, 0u);
    g_debug_byte = 1u;
    out.clear();
    pts = { &planet, &planet };
    ks  = { 5u,      6u };
    mts::auto_survey::hk_find_auto_survey_order(&c1, nullptr, 1u, 1u, 1u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.rules_fallbacks == 2u && st.rules_7d_evals == 0u,
               "Non-zero GameRules debug byte falls back cleanly");

    // Null design_ref fallback
    install_mock_env(true, true, false, 0u);
    g_return_null_design = true;
    out.clear();
    pts = { &planet };
    ks  = { 5u };
    mts::auto_survey::hk_find_auto_survey_order(&c1, nullptr, 1u, 1u, 1u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.inner_fallbacks == 1u && st.inner_dtor_calls == 0u,
               "Null design_ref falls back without running uninitialized dtor");

    // Nested recursion with distinct countries
    install_mock_env(true, true, false, 0u);
    g_tls_nested_once    = true;
    g_tls_nested_country = &c2;
    out.clear();
    pts = { &planet, &planet };
    ks  = { 5u,      6u };
    mts::auto_survey::hk_find_auto_survey_order(&c1, nullptr, 1u, 1u, 1u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.outer_calls == 2u && g_mock.bad_layout == 0u && g_mock.bad_self_ptr == 0u,
               "Nested recursive scope isolates distinct countries cleanly");

    g_tls_plan_targets = nullptr;
    g_tls_plan_kinds   = nullptr;
    g_tls_results      = nullptr;
}

void test_shadow_verifier_detects_faults() {
    std::printf("\n[Test 4] Shadow Verifier Catches Return Diff, Ship Mutation & RNG Drift\n");

    MockCountry c{ 1001u, {} };
    c.design_handles[5] = 0x105u;
    std::vector<uint8_t> out;
    std::vector<uint8_t> ks = { 5u };

    // A) Return mismatch
    install_mock_env(true, true, false, UINT64_MAX);
    MockTarget bad_ret{ g_planet_vtbl, 1u, true, true, false, false, true };
    bad_ret.force_orig_mismatch = true;
    std::vector<MockTarget*> pts = { &bad_ret };
    g_tls_plan_targets = &pts; g_tls_plan_kinds = &ks; g_tls_results = &out; g_tls_tooltip_arg = nullptr;
    mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
    auto st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.verify_mismatches > 0u, "Shadow verifier catches return mismatch");
    check_cond(out.size() == 1u && out[0] == 0u, "Rule mismatch returns the reference result");
    check_cond(g_mock.orig_inner == 1u && g_mock.orig_rules == 2u,
               "No additional retry of either reference call after a mismatch");
    const auto verify_count = st.verify_checks;
    out.clear();
    mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.verify_checks == verify_count && g_mock.orig_inner == 2u &&
               out.size() == 1u && out[0] == 0u, "Subsequent scope bypasses both caches");
    mts::auto_survey::reset_auto_survey_stats();
    std::thread after_failure([&]() {
        std::vector<uint8_t> local;
        g_tls_plan_targets = &pts; g_tls_plan_kinds = &ks; g_tls_results = &local;
        mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
        g_tls_results = nullptr; g_tls_plan_targets = nullptr; g_tls_plan_kinds = nullptr;
    });
    after_failure.join();
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.verify_checks == 0u && st.inner_cache_misses == 0u &&
               g_mock.orig_inner == 3u, "Stats reset and a new thread do not reopen a failed cache");
    char summary[1024]{}, state[2048]{};
    size_t state_len = 0;
    mts::auto_survey::format_auto_survey_shutdown_summary(summary, sizeof(summary), st);
    mts::auto_survey::append_opt_auto_survey_json(state, sizeof(state), &state_len);
    check_cond(std::strstr(summary, "cache_suspended=1") != nullptr &&
               std::strstr(state, "\"cache_suspended\": true") != nullptr,
               "Suspension remains visible in logs and JSON after counter reset");

    // A different failure at the station boundary, with a finite verification budget.
    install_mock_env(true, false, false, 1u);
    MockTarget station{ g_planet_vtbl, 4u, true, true, false, false, true };
    station.force_station_mismatch = true;
    pts = { &station, &station }; ks = { 5u, 5u }; out.clear();
    mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.verify_checks == 1u && st.verify_mismatches == 1u &&
               out.size() == 2u && out[0] == 0u && out[1] == 0u,
               "Station mismatch returns reference and falls back inside the same scope");
    check_cond(g_mock.orig_inner == 2u && st.inner_cache_hits == 0u &&
               g_mock.ship_ctor == g_mock.ship_dtor,
               "Exhausted verification budget keeps fallback active and cleanup balanced");
    ks = { 5u }; out.clear();

    // B) Temp ship byte mutation
    install_mock_env(true, false, false, UINT64_MAX);
    MockTarget mut_ship{ g_planet_vtbl, 2u, true, true, false, false, true };
    mut_ship.mutate_ship_in_e8 = true;
    pts = { &mut_ship };
    mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.verify_ship_byte_diffs == 1u && st.verify_mismatches >= 1u,
               "Shadow verifier catches 0x538B temp_ship byte mutation");
    mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
    check_cond(mts::auto_survey::get_auto_survey_stats().verify_checks == 1u &&
               g_mock.orig_inner == 2u, "Ship mutation disables cache even if results agree");

    // C) RNG counter drift
    install_mock_env(true, false, false, UINT64_MAX);
    MockTarget bad_rng{ g_planet_vtbl, 3u, true, true, false, false, true };
    bad_rng.bump_rng_in_e8 = true;
    pts = { &bad_rng };
    mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
    st = mts::auto_survey::get_auto_survey_stats();
    check_cond(st.verify_rng_diffs == 1u && st.verify_mismatches >= 1u,
               "Shadow verifier catches GlobalRNG count drift");
    mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 0u, 0u);
    check_cond(mts::auto_survey::get_auto_survey_stats().verify_checks == 1u &&
               g_mock.orig_inner == 2u, "RNG drift disables cache even if results agree");

    g_tls_plan_targets = nullptr;
    g_tls_plan_kinds   = nullptr;
    g_tls_results      = nullptr;
}

void test_multithread_isolation() {
    std::printf("\n[Test 5] Multi-Thread Per-Thread Scope Isolation (4 Threads)\n");

    install_mock_env(true, true, false, 0u);
    std::atomic<uint32_t> ok_threads{0};
    std::vector<std::thread> workers;
    for (uint32_t t_idx = 0; t_idx < 4u; ++t_idx) {
        workers.emplace_back([t_idx, &ok_threads]() {
            MockCountry c{};
            c.id = 1000u + t_idx + 1u;
            c.design_handles[5] = (0x5000u + (t_idx << 8)) | 5u;
            c.design_handles[6] = (0x6000u + (t_idx << 8)) | 6u;
            c.design_handles[9] = (0x9000u + (t_idx << 8)) | 9u;
            std::vector<MockTarget>  targets;
            std::vector<MockTarget*> plan_targets;
            std::vector<uint8_t>     plan_kinds;
            build_test_workload(targets, plan_targets, plan_kinds);
            std::vector<uint8_t> out;
            g_tls_plan_targets = &plan_targets;
            g_tls_plan_kinds   = &plan_kinds;
            g_tls_results      = &out;
            g_tls_tooltip_arg  = nullptr;
            for (int iter = 0; iter < 5; ++iter) {
                out.clear();
                mts::auto_survey::hk_find_auto_survey_order(&c, nullptr, 1u, 1u, 1u);
            }
            if (out.size() == 300u) {
                ++ok_threads;
            }
            g_tls_plan_targets = nullptr;
            g_tls_plan_kinds   = nullptr;
            g_tls_results      = nullptr;
        });
    }
    for (auto& w : workers) w.join();

    const auto st = mts::auto_survey::get_auto_survey_stats();
    check_cond(ok_threads == 4u && st.outer_calls == 20u &&
               st.inner_cache_misses == 60u && st.inner_dtor_calls == 60u &&
               g_mock.bad_layout == 0u && g_mock.bad_self_ptr == 0u && g_mock.bad_arg_order == 0u,
               "4 concurrent threads isolated with 20 scopes, 60 misses, 60 dtors, 0 errors");
}

void test_ini_and_parsers() {
    std::printf("\n[Test 6] INI Keys, Env-Var Precedence & Helper Parsers\n");

    check_cond(mts::auto_survey::auto_survey_kind_to_slot(5u) == 0 &&
               mts::auto_survey::auto_survey_kind_to_slot(6u) == 1 &&
               mts::auto_survey::auto_survey_kind_to_slot(9u) == 2 &&
               mts::auto_survey::auto_survey_kind_to_slot(10u) == -1 &&
               mts::auto_survey::auto_survey_kind_to_slot(0u) == -1,
               "auto_survey_kind_to_slot maps {5,6,9}->{0,1,2}, others->-1");

    check_cond(mts::auto_survey::parse_auto_survey_verify_limit(L"0") == 0u &&
               mts::auto_survey::parse_auto_survey_verify_limit(L"off") == 0u &&
               mts::auto_survey::parse_auto_survey_verify_limit(L"1") == UINT64_MAX &&
               mts::auto_survey::parse_auto_survey_verify_limit(L"all") == UINT64_MAX &&
               mts::auto_survey::parse_auto_survey_verify_limit(L"256") == 256u,
               "parse_auto_survey_verify_limit handles off/all/numeric values");

    // Clean env before testing INI loader
    SetEnvironmentVariableW(mts::kEnvAutoSurveyCache, nullptr);
    SetEnvironmentVariableW(mts::kEnvAutoSurveyRulesCache, nullptr);
    SetEnvironmentVariableW(mts::kEnvAutoSurveyProbe, L"1"); // pre-existing env must win
    SetEnvironmentVariableW(mts::kEnvAutoSurveyVerify, nullptr);

    const char* ini =
        "[auto_survey]\n"
        "MTS_OPT_AUTO_SURVEY_CACHE = 1\n"
        "MTS_OPT_AUTO_SURVEY_RULES_CACHE = 0\n"
        "MTS_OPT_AUTO_SURVEY_PROBE = 0\n"
        "MTS_AUTO_SURVEY_VERIFY = 64\n";
    const mts::IniLoadResult res = mts::config_apply_ini_buffer(ini, std::strlen(ini));
    check_cond(res.keys_loaded == 3u && res.keys_skipped_env == 1u,
               "INI loader loads 3 new keys and respects pre-existing env var");

    wchar_t buf[32]{};
    GetEnvironmentVariableW(mts::kEnvAutoSurveyCache, buf, 32u);
    check_cond(std::wcscmp(buf, L"1") == 0, "MTS_OPT_AUTO_SURVEY_CACHE loaded from INI");
    GetEnvironmentVariableW(mts::kEnvAutoSurveyRulesCache, buf, 32u);
    check_cond(std::wcscmp(buf, L"0") == 0, "MTS_OPT_AUTO_SURVEY_RULES_CACHE loaded from INI");
    GetEnvironmentVariableW(mts::kEnvAutoSurveyProbe, buf, 32u);
    check_cond(std::wcscmp(buf, L"1") == 0, "Pre-existing MTS_OPT_AUTO_SURVEY_PROBE env var wins");
    GetEnvironmentVariableW(mts::kEnvAutoSurveyVerify, buf, 32u);
    check_cond(std::wcscmp(buf, L"64") == 0, "MTS_AUTO_SURVEY_VERIFY loaded from INI");

    // Test default-off init_opt_auto_survey
    SetEnvironmentVariableW(mts::kEnvAutoSurveyCache, nullptr);
    SetEnvironmentVariableW(mts::kEnvAutoSurveyProbe, nullptr);
    SetEnvironmentVariableW(mts::kEnvAutoSurveyRulesCache, nullptr);
    SetEnvironmentVariableW(mts::kEnvAutoSurveyVerify, nullptr);
    mts::MtContext ctx{};
    ctx.exe_base = 0u;
    const mts::OptModuleResult mr = mts::auto_survey::init_opt_auto_survey(ctx);
    check_cond(!mr.enabled && !mr.installed && mr.hooks_ok == 0u && mr.hooks_failed == 0u,
               "init_opt_auto_survey defaults OFF with 0 hooks when INI/env unset");
}

} // namespace

int main() {
    init_mock_vtables();
    std::printf("=== test_auto_survey (Track 1: 0x00e0f040 / 0x00ebc370 / 0x00eba5a0) ===\n");
    test_pe64_signatures_and_overlap();
    test_parity_and_reuse_counts();
    test_fallback_edges_and_recursion();
    test_shadow_verifier_detects_faults();
    test_multithread_isolation();
    test_ini_and_parsers();

    mts::auto_survey::shutdown_opt_auto_survey(false);
    std::printf("\nSummary: %d PASS, %d FAIL\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
