#pragma once

#include "mt_module.h"
#include <cstdint>

namespace mts {

OptModuleResult init_diag_wave3(const MtContext& ctx);
void            shutdown_diag_wave3(bool process_terminating);

bool     w3_diag_active() noexcept;
bool     w3_in_c83590() noexcept;
uint64_t w3_qpc_now() noexcept;
void     w3_ext_add(uint32_t ext_id, uint64_t qpc_dur) noexcept; // 0=AS2_out, 1=AI_bpW, 2=AI_bpH

} // namespace mts

extern "C" void w3_enter_thunk();
extern "C" void w3_exit_thunk();
extern "C" uintptr_t w3_on_enter(uint32_t hook_id, uintptr_t orig_ret_addr, uintptr_t orig_rcx, uintptr_t* ret_addr_slot);
extern "C" uintptr_t w3_on_exit(uintptr_t entry_rsp);
