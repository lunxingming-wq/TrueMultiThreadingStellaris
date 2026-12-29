#pragma once

#include <cstddef>
#include <cstdint>
#include <windows.h>

namespace mts {

struct IniLoadResult {
    bool     found                        = false;
    uint32_t keys_loaded                  = 0; // MTS_* keys applied via SetEnvironmentVariableA
    uint32_t keys_skipped_env             = 0; // MTS_* keys skipped because already set in process env
    uint32_t keys_ignored                 = 0; // non-MTS_* keys, empty values, or malformed lines
    uint32_t duplicate_keys_overridden    = 0; // duplicate MTS_* keys within same INI file overridden by later line
    uint32_t lines_parsed                 = 0;
    char     ini_path_utf8[MAX_PATH * 3]  = {};
    char     skipped_keys_sample[256]     = {}; // Comma-separated sample of keys skipped due to pre-existing env vars
};

// Parse an in-memory INI buffer and apply MTS_* keys via SetEnvironmentVariableA
// ONLY when the key is NOT already set in the current process environment.
// Later duplicate keys within the same INI buffer override earlier lines in that buffer,
// while any pre-existing process environment variable ALWAYS takes strict precedence.
IniLoadResult config_apply_ini_buffer(const char* data, size_t len);

// Read and apply an INI file at `ini_path`. If the file does not exist or cannot be opened,
// returns result with found=false and zero side effects.
IniLoadResult config_load_ini_file(const wchar_t* ini_path);

// Locate `stellaris_mt.ini` in the same directory as `dll_mod` (via GetModuleFileNameW)
// and apply it with strict env-var-wins precedence.
IniLoadResult config_load_ini_for_module(HMODULE dll_mod);

// Explicit Track 2 INI configuration (all options default OFF / safe):
//   MTS_MONTH_EDGE_DIAG            (bool, default false)
//   MTS_MONTH_EDGE_DIAG_MIN_US     (int,  default 1000, clamped [0, 10000000])
//   MTS_MONTH_EDGE_DIAG_COLLECT_MIN(int,  default 64,   clamped [0, 1000000])
//   MTS_MONTH_EDGE_DIAG_HOOK_OUTERS(bool, default true when master enabled)
//   MTS_MONTH_EDGE_DIAG_NODE       (bool, default false; MEDG v2 root/EnsureUpdated/7c2070 sub-timers)
//   MTS_MONTH_EDGE_DIAG_OUT        (wide path, optional; default <dll_dir>\month_edge_diag.bin)
struct MonthEdgeDiagConfig {
    bool     enabled            = false;
    bool     hook_outers        = true;
    bool     node_diag          = false;
    int      min_us             = 1000;
    int      collect_min        = 64;
    wchar_t  out_path[MAX_PATH] = {};
};

MonthEdgeDiagConfig config_read_month_edge_diag() noexcept;

// Track 3: Stellaris v4.6.2 (9281) load-time trigger stability guard INI keys & reader.
// Default OFF (`MTS_OPT_LOAD_GUARD=0`) so v3.14, unknown binaries, and baseline runs are unaffected.
namespace config_keys {
inline constexpr const wchar_t kLoadGuard[]         = L"MTS_OPT_LOAD_GUARD";
inline constexpr const wchar_t kLoadGuardValidate[] = L"MTS_OPT_LOAD_GUARD_VALIDATE";
inline constexpr const wchar_t kLoadGuardResolve[]  = L"MTS_OPT_LOAD_GUARD_RESOLVE";
} // namespace config_keys

struct LoadGuardConfig {
    bool enable          = false;
    bool enable_validate = true;
    bool enable_resolve  = true;
};

LoadGuardConfig config_read_load_guard() noexcept;

// Track 1 (opt_auto_survey) canonical INI / environment variable keys (all default OFF).
inline constexpr const wchar_t* kEnvAutoSurveyCache      = L"MTS_OPT_AUTO_SURVEY_CACHE";
inline constexpr const wchar_t* kEnvAutoSurveyRulesCache = L"MTS_OPT_AUTO_SURVEY_RULES_CACHE";
inline constexpr const wchar_t* kEnvAutoSurveyProbe      = L"MTS_OPT_AUTO_SURVEY_PROBE";
inline constexpr const wchar_t* kEnvAutoSurveyVerify     = L"MTS_AUTO_SURVEY_VERIFY";

// Opt 1 (opt_design_memo) canonical INI / environment variable keys (all default OFF).
inline constexpr const wchar_t* kEnvDesignMemo           = L"MTS_OPT_DESIGN_MEMO";
inline constexpr const wchar_t* kEnvDesignMemoAux        = L"MTS_OPT_DESIGN_MEMO_AUX";
inline constexpr const wchar_t* kEnvDesignMemoGate       = L"MTS_OPT_DESIGN_MEMO_GATE";
inline constexpr const wchar_t* kEnvDesignMemoVerify     = L"MTS_OPT_DESIGN_MEMO_VERIFY";

} // namespace mts
