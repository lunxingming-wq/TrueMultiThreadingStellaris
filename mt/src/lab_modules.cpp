#include "lab_modules.h"

#include "diag_full_dump.h"
#include "diag_heap_guard.h"
#include "diag_wave3.h"
#include "fix_stale_modifier_refs.h"
#include "opt_auto_survey.h"
#include "opt_combat_sweep.h"
#include "opt_design_memo.h"
#include "opt_distance_sort.h"
#include "opt_file_index.h"
#include "opt_fleet_ahead.h"
#include "opt_fleet_totals.h"
#include "opt_idle_fleet.h"
#include "opt_load_lookup.h"
#include "opt_log_lines.h"
#include "opt_modnode_fast.h"
#include "opt_modnode_lazy.h"
#include "opt_ui_refresh.h"
#include "opt_wave3.h"

#include <iterator>

namespace mts::lab {
namespace {

struct Module {
    const char*     json_key;
    OptModuleResult (*init)(const MtContext& ctx);
    void            (*shutdown)(bool process_terminating);
    void            (*append_json)(char* buf, size_t buf_cap, size_t* pos); // nullptr: reports only to the log
};

// Order matters: a later module may refuse to start when an earlier one owns its hook target.
constexpr Module kModules[] = {
    { "auto_survey",     &auto_survey::init_opt_auto_survey,    &auto_survey::shutdown_opt_auto_survey,    &auto_survey::append_opt_auto_survey_json    },
    { "design_memo",     &design_memo::init_opt_design_memo,    &design_memo::shutdown_opt_design_memo,    &design_memo::append_opt_design_memo_json    },
    { "modnode_lazy",    &modnode_lazy::init_opt_modnode_lazy,  &modnode_lazy::shutdown_opt_modnode_lazy,  &modnode_lazy::append_opt_modnode_lazy_json  },
    { "modnode_fast",    &modnode_fast::init_opt_modnode_fast,  &modnode_fast::shutdown_opt_modnode_fast,  &modnode_fast::append_opt_modnode_fast_json  },
    { "wave3",           &wave3::init_opt_wave3,                &wave3::shutdown_opt_wave3,                &wave3::append_opt_wave3_json                },
    { "distance_sort",   &distance_sort::init_opt_distance_sort, &distance_sort::shutdown_opt_distance_sort, &distance_sort::append_opt_distance_sort_json },
    { "combat_sweep",    &combat_sweep::init_opt_combat_sweep,  &combat_sweep::shutdown_opt_combat_sweep,  &combat_sweep::append_opt_combat_sweep_json  },
    { "file_index",      &file_index::init_opt_file_index,      &file_index::shutdown_opt_file_index,      &file_index::append_opt_file_index_json      },
    { "fleet_ahead",     &fleet_ahead::init_opt_fleet_ahead,    &fleet_ahead::shutdown_opt_fleet_ahead,    &fleet_ahead::append_opt_fleet_ahead_json    },
    { "fleet_totals",    &fleet_totals::init_opt_fleet_totals,  &fleet_totals::shutdown_opt_fleet_totals,  &fleet_totals::append_opt_fleet_totals_json  },
    { "idle_fleet",      &idle_fleet::init_opt_idle_fleet,      &idle_fleet::shutdown_opt_idle_fleet,      &idle_fleet::append_opt_idle_fleet_json      },
    { "load_lookup",     &load_lookup::init_opt_load_lookup,    &load_lookup::shutdown_opt_load_lookup,    &load_lookup::append_opt_load_lookup_json    },
    { "log_lines",       &log_lines::init_opt_log_lines,        &log_lines::shutdown_opt_log_lines,        &log_lines::append_opt_log_lines_json        },
    { "ui_refresh",      &ui_refresh::init_opt_ui_refresh,      &ui_refresh::shutdown_opt_ui_refresh,      &ui_refresh::append_opt_ui_refresh_json      },
    { "stale_modifier_refs", &stale_modifier_refs::init_fix_stale_modifier_refs, &stale_modifier_refs::shutdown_fix_stale_modifier_refs, nullptr },
    { "diag_wave3",      &init_diag_wave3,                      &shutdown_diag_wave3,                      nullptr                                      },
    { "diag_heap_guard", &heap_guard::init_diag_heap_guard,     &heap_guard::shutdown_diag_heap_guard,     nullptr                                      },
    { "diag_full_dump",  &full_dump::init_diag_full_dump,       &full_dump::shutdown_diag_full_dump,       nullptr                                      },
};

bool g_enabled[std::size(kModules)] = {};

} // namespace

void init_all(const MtContext& ctx, LogResultFn log_result) {
    for (size_t i = 0; i < std::size(kModules); ++i) {
        const OptModuleResult r = kModules[i].init(ctx);
        g_enabled[i] = r.enabled;
        if (log_result) log_result(r);
    }
}

void shutdown_all(bool process_terminating) {
    for (size_t i = std::size(kModules); i-- > 0;) {
        if (g_enabled[i]) kModules[i].shutdown(process_terminating);
        g_enabled[i] = false;
    }
}

void append_json(char* buf, size_t buf_cap, size_t* pos) {
    for (size_t i = 0; i < std::size(kModules); ++i) {
        const Module& m = kModules[i];
        if (!m.append_json) continue;
        mts_json_appendf(buf, buf_cap, pos, "\n    \"%s\": ", m.json_key);
        const size_t before = *pos;
        if (g_enabled[i]) m.append_json(buf, buf_cap, pos);
        if (*pos == before) mts_json_appendf(buf, buf_cap, pos, "{\"enabled\": false}");
        mts_json_appendf(buf, buf_cap, pos, ",");
    }
}

} // namespace mts::lab
