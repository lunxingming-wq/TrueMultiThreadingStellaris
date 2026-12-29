#pragma once
#include <cstdlib>
#include <cwchar>

// Only for the optional, read-only game file checks in the Windows test suites.
// An explicit local target wins over old development-machine fallback paths.
namespace community_tests {
inline const char* game_path(const char* fallback) {
    static char path[32768]{};
    size_t len = 0;
    return ::getenv_s(&len, path, sizeof(path), "STELLARIS_V462_EXE") == 0 && len > 1
        ? path : fallback;
}
inline const wchar_t* game_path(const wchar_t* fallback) {
    static wchar_t path[32768]{};
    size_t len = 0;
    return ::_wgetenv_s(&len, path, sizeof(path) / sizeof(*path), L"STELLARIS_V462_EXE") == 0 && len > 1
        ? path : fallback;
}
}
