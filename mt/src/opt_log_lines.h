#pragma once

#include "mt_module.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace mts::log_lines {

// Problem: before the game writes a text to one of its logs (0x01D03430), it makes "\r\n" of every
// "\n", one after the other, and moves the whole rest of the text each time. That does not matter for
// one line. But the last step of loading writes the description of all modifiers as one text
// (0x00403270), more than ten thousand lines.
//
// Measured while loading (run F64): 6.5 s of the main thread, nearly all of it in memmove.
//
// Change: the new text is made in one go and put into the string of the game in one piece.
//
//   MTS_OPT_LOG_LINES_MASK   = 1  (default 0)
//   MTS_OPT_LOG_LINES_VERIFY = 1  makes the text in the way of the game as well and counts differences

OptModuleResult init_opt_log_lines(const MtContext& ctx);
void            shutdown_opt_log_lines(bool process_terminating);
void            append_opt_log_lines_json(char* buf, size_t buf_cap, size_t* pos);

// Public for the tests.
std::string with_windows_lines(std::string_view text, size_t line_ends);
// The game's own function: replaces `n` characters at `at` of its string by `text`.
using ReplaceFn = void*(__fastcall*)(uint8_t* string, size_t at, size_t n, const char* text, size_t size);
void            use_replace(ReplaceFn replace, bool verify);
void __fastcall convert(uint8_t* string);
// Makes the code at `at` call convert(rsp + 40h) and go on at `behind`.
bool            install_at(uintptr_t at, const uint8_t (&before)[7], uintptr_t behind);
uint32_t        wrong_texts() noexcept;

} // namespace mts::log_lines
