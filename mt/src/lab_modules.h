#pragma once

#include "mt_module.h"

// ============================================================================
// Registry of modules added on top of upstream TrueMultiThreadingStellaris.
// ============================================================================
// Upstream modules stay wired by hand in dllmain.cpp so upstream merges stay small.
// A new module of ours needs exactly one row in lab_modules.cpp. See mt/LAB_GUIDE.md.

namespace mts::lab {

using LogResultFn = void (*)(const OptModuleResult& result);

void init_all(const MtContext& ctx, LogResultFn log_result);   // Table order
void shutdown_all(bool process_terminating);                   // Reverse order, enabled modules only
void append_json(char* buf, size_t buf_cap, size_t* pos);      // `"key": {...},` per reporting module

} // namespace mts::lab
