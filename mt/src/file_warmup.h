#pragma once

#include <atomic>
#include <cstdint>
#include <cwctype>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>
#include <windows.h>

// Opens the files the game needed last time a little before it needs them again. Used by opt_file_index.cpp.
//
// The files are only opened for reading and closed again, with all kinds of sharing allowed, so the game
// can open the same file at any time. A list that is old or damaged costs time and nothing else.

namespace mts::file_index {

// Files in the order in which they were first opened.
class FileList {
public:
    static constexpr size_t kMost = 100000;

    // False: it is in the list already, or the list is full.
    bool add(const std::wstring& path) {
        const std::lock_guard<std::mutex> g(lock_);
        if (files_.size() >= kMost || !known_.insert(hash(path)).second) return false;
        files_.push_back(path);
        return true;
    }

    bool has(const std::wstring& path) const {
        const std::lock_guard<std::mutex> g(lock_);
        return known_.count(hash(path)) != 0;
    }

    size_t size() const {
        const std::lock_guard<std::mutex> g(lock_);
        return files_.size();
    }

    // `before`: the list of last time. If there are clearly fewer files now, the game was closed early, and
    // the others are kept behind the new ones. Otherwise they are forgotten, for example those of old mods.
    // Writes a second file first, which then takes the place of the first, so that nobody reads half a list.
    bool save(const std::wstring& to, const std::vector<std::wstring>& before) const {
        std::string text = "# Files the game opened, in this order. Written by stellaris_mt for a faster start, can be deleted.\r\n";
        {
            const std::lock_guard<std::mutex> g(lock_);
            text.reserve(files_.size() * 128);
            for (const std::wstring& f : files_) append(text, f);
            if (files_.size() < before.size() / 4 * 3) {
                for (const std::wstring& f : before) {
                    if (!known_.count(hash(f))) append(text, f);
                }
            }
        }
        const std::wstring part = to + L".new";
        const HANDLE       h    = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD      n    = 0;
        const bool good = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr) && n == text.size();
        CloseHandle(h);
        for (int i = 0; good && i < 20; ++i) { // the old list may be in use for a moment, for example by a virus scanner
            if (MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
            if (GetLastError() != ERROR_ACCESS_DENIED && GetLastError() != ERROR_SHARING_VIOLATION) break;
            Sleep(25);
        }
        DeleteFileW(part.c_str());
        return false;
    }

    static std::vector<std::wstring> read(const std::wstring& from) {
        std::vector<std::wstring> files;
        const HANDLE h = CreateFileW(from.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return files;
        LARGE_INTEGER size{};
        std::string   text;
        if (GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart < (64ll << 20)) {
            text.resize(static_cast<size_t>(size.QuadPart));
            DWORD n = 0;
            if (!ReadFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr)) n = 0;
            text.resize(n);
        }
        CloseHandle(h);
        for (size_t at = 0; at < text.size() && files.size() < kMost;) {
            size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            size_t n = end - at;
            if (n && text[at + n - 1] == '\r') --n;
            wchar_t   line[1024];
            const int w = n > 3 && text[at + 1] == ':' && text[at + 2] == '\\' // only full paths on a drive
                              ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data() + at, static_cast<int>(n), line, static_cast<int>(std::size(line)))
                              : 0;
            if (w > 0) files.emplace_back(line, static_cast<size_t>(w));
            at = end + 1;
        }
        return files;
    }

private:
    static void append(std::string& text, const std::wstring& f) {
        char      line[4 * 1024];
        const int n = WideCharToMultiByte(CP_UTF8, 0, f.data(), static_cast<int>(f.size()), line, sizeof(line), nullptr, nullptr);
        if (n > 0) text.append(line, static_cast<size_t>(n)).append("\r\n");
    }

    static uint64_t hash(const std::wstring& path) noexcept {
        uint64_t h = 0xcbf29ce484222325ull;
        for (const wchar_t c : path) h = (h ^ static_cast<uint64_t>(c == L'/' ? L'\\' : std::towlower(c))) * 0x100000001b3ull;
        return h;
    }

    mutable std::mutex           lock_;
    std::unordered_set<uint64_t> known_;
    std::vector<std::wstring>    files_;
};

// Has to live as long as the process: the threads use it until they are done.
class Warmup {
public:
    struct Numbers {
        size_t   listed = 0;
        uint64_t opened = 0, game_was_first = 0, gone = 0;
        uint32_t ms = 0; // from the start to the end of the last thread, 0: not done yet
    };

    // What start() opens: `files`, except those that are in `seen` by then. `read`: also reads them, which
    // brings them into the file cache of Windows.
    void prepare(std::vector<std::wstring> files, const FileList& seen, bool read) {
        files_ = std::move(files);
        seen_  = &seen;
        read_  = read;
    }

    // Not while a dll is loaded, see start_early() in opt_file_index.cpp.
    void start(int threads) noexcept {
        began_ = GetTickCount64();
        for (int i = 0; i < threads && !files_.empty(); ++i) {
            running_.fetch_add(1);
            const HANDLE h = CreateThread(nullptr, 256 * 1024, &run, this, CREATE_SUSPENDED, nullptr);
            if (!h) {
                running_.fetch_sub(1);
                break;
            }
            SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL);
            ResumeThread(h);
            CloseHandle(h);
        }
    }

    const std::vector<std::wstring>& files() const noexcept { return files_; }

    Numbers numbers() const noexcept {
        Numbers n;
        n.listed         = files_.size();
        n.opened         = opened_.load();
        n.game_was_first = first_.load();
        n.gone           = gone_.load();
        n.ms             = ms_.load();
        return n;
    }

private:
    static DWORD WINAPI run(void* self) {
        static_cast<Warmup*>(self)->work();
        return 0;
    }

    void work() noexcept {
        std::vector<char> buffer;
        try {
            if (read_) buffer.resize(256 * 1024);
        } catch (...) { // no memory: only open them
        }
        for (;;) {
            const size_t i = next_.fetch_add(1);
            if (i >= files_.size()) break;
            const std::wstring& f = files_[i];
            if (seen_->has(f)) {
                first_.fetch_add(1);
                continue;
            }
            const HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                gone_.fetch_add(1);
                continue;
            }
            DWORD n = 1;
            while (!buffer.empty() && n && ReadFile(h, buffer.data(), static_cast<DWORD>(buffer.size()), &n, nullptr)) {}
            CloseHandle(h);
            opened_.fetch_add(1);
        }
        if (running_.fetch_sub(1) == 1) ms_.store(static_cast<uint32_t>(GetTickCount64() - began_) + 1);
    }

    std::vector<std::wstring> files_;
    const FileList*           seen_  = nullptr;
    bool                      read_  = false;
    ULONGLONG                 began_ = 0;
    std::atomic<size_t>       next_{ 0 };
    std::atomic<int>          running_{ 0 };
    std::atomic<uint64_t>     opened_{ 0 }, first_{ 0 }, gone_{ 0 };
    std::atomic<uint32_t>     ms_{ 0 };
};

// Saves the list whenever no file was added for `quiet` steps in a row, for `steps` steps. That is once
// or twice while loading and again afterwards. Not done at the end of the process, when the other threads
// are gone and may have left a lock taken. Returns how often it was saved.
inline int save_when_quiet(const FileList& list, const std::vector<std::wstring>& before, const std::wstring& to, DWORD step_ms, int quiet, int steps, size_t fewest) {
    size_t last = 0, saved = 0;
    int    same = 0, times = 0;
    for (int i = 0; i < steps; ++i) {
        Sleep(step_ms);
        const size_t n = list.size();
        same = n == last ? same + 1 : 0;
        last = n;
        if (same < quiet || n == saved || n < fewest) continue;
        if (list.save(to, before)) ++times;
        saved = n; // also when it did not work: not tried again until there is something new
    }
    return times;
}

} // namespace mts::file_index
