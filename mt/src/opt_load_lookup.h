#pragma once

#include "load_lookup.h"
#include "mt_module.h"

#include <cstdint>

namespace mts::load_lookup {

// Problem: while loading, the game searches two long lists from one end to the other each time.
//   - Things to do after loading (0x02A427A8). Whenever one of many short-lived objects is destroyed,
//     0x01D7D380 looks through the whole list for entries of this object.
//   - All modifiers (0x02A42D50). Each new one is compared with all others (0x004040C0), and each
//     name in a script that may be a modifier is searched for in the same way (0x002D4990).
//
// Measured in the main thread (run H10): 8.5 s, 4.8 s and 3.2 s of 158 s.
//
// Change: it is remembered which objects have entries and where each modifier is, see load_lookup.h.
// The game's own code still does everything else, also the removing.
//
//   MTS_OPT_LOAD_LOOKUP_MASK   = 1 things to do after loading, 2 modifiers  (default 0)
//   MTS_OPT_LOAD_LOOKUP_VERIFY = 1 searches as well and counts differences

OptModuleResult init_opt_load_lookup(const MtContext& ctx);
void            shutdown_opt_load_lookup(bool process_terminating);
void            append_opt_load_lookup_json(char* buf, size_t buf_cap, size_t* pos);

// Public for the tests: the functions of the game that change the list of things to do, what is
// called instead of them, and the places in the middle of functions that ask for a modifier.
using RemoveFn = void(__fastcall*)(uint8_t* list, const void* owner);
using InsertFn = void*(__fastcall*)(uint8_t* list, int32_t place, const uint8_t* entry);
void             use_list(uint8_t* list, RemoveFn remove, InsertFn insert, bool verify);
void __fastcall  remove_owner(uint8_t* list, const void* owner);
void* __fastcall insert_entry(uint8_t* list, int32_t place, const uint8_t* entry);

void     use_modifiers(const List* modifiers, bool verify);
bool     install_name(uintptr_t at, const uint8_t (&before)[7], uintptr_t found, uintptr_t missing);
bool     install_new(uintptr_t at, const uint8_t (&before)[7], uintptr_t found, uintptr_t missing);
bool     install_write(uintptr_t at, const uint8_t (&before)[7]);
uint32_t wrong_answers() noexcept;

} // namespace mts::load_lookup
