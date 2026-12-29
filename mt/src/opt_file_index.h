#pragma once

#include "mt_module.h"

#include <cstdint>

namespace mts::file_index {

// Problem: the game finds a file by asking for it in the folder of every mod, one after the other,
// and in its own folder last (PhysFS, 0x01D2AF00 and 0x01D2BDD0). With 58 mods that is about 58
// questions to Windows for each file, nearly all answered "no". Opening asks twice (0x01D55E30).
//
// Measured while loading (run H10): the main thread spends 27% of 158 s in GetFileAttributesEx and
// 9% in CreateFile, and waits another 48 s for worker threads that mostly do the same.
//
// Change: "no" is answered from lists of the folders, see file_index.h. If a file is there, Windows
// is asked as before. The folder with the saves and settings is left out.
//
// Bit 2 and 4: opening a file for the first time takes about 5 ms, because it is checked for viruses. That
// is 100 to 150 s of all threads together (runs F65 and F74), and the game often waits for it. So the
// files the game opened last time are opened early, by a few threads of low priority, see file_warmup.h.
// They are checked like before, only sooner. The names are kept in stellaris_mt_files.txt next to the dll.
// Start with an empty file cache (runs F83 to F105): 1 = 104 s, 3 = 99 s, 7 = 76 s (66 to 100 s). With the files
// still in memory all are the same (33 s). Eight threads are not better than four (76 and 162 s).
//
//   MTS_OPT_FILE_INDEX_MASK    = 0  sum of 1 = "no" from lists, 2 = open files early, 4 = read them as well (needs 2)
//   MTS_OPT_FILE_INDEX_THREADS = 4  threads that open files early
//   MTS_OPT_FILE_INDEX_LIST    =    another place for the names: a full path, or below the folder of the dll
//   MTS_OPT_FILE_INDEX_VERIFY  = 1  asks Windows as well and counts differences
//   MTS_OPT_FILE_INDEX_TIMING  = 1  logs how long opening the files that are there takes

OptModuleResult init_opt_file_index(const MtContext& ctx);
void            shutdown_opt_file_index(bool process_terminating);
void            append_opt_file_index_json(char* buf, size_t buf_cap, size_t* pos);

// Public for the tests. The two functions of the game, and what is called instead of them.
using StatFn = int(__fastcall*)(const char* root, const char* name, void* out);
using OpenFn = void*(__fastcall*)(const char* root, const char* name, int mode);
void             use_functions(StatFn stat, OpenFn open, bool verify, bool timing = false);
void             use_lists(bool on) noexcept;                                // bit 1
void             open_early(const wchar_t* list, int threads, bool read);    // bit 2 and 4, starts with the first question
int __fastcall   stat_file(const char* root, const char* name, void* out);
void* __fastcall open_file(const char* root, const char* name, int mode);
uint32_t         wrong_answers() noexcept;

} // namespace mts::file_index
