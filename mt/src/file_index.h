#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <intrin.h>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <windows.h>

// Which files are NOT in a folder, answered without asking Windows. Used by opt_file_index.cpp.
//
// Each folder is listed once, when somebody first asks about something inside it. Only "missing" is
// ever answered from the lists; for everything else the caller has to ask Windows as before. So the
// lists can only be wrong about files that are created after a folder was listed.
//
// No locks on the way to an answer: a list never changes once it is visible to other threads. Lists
// are kept until the process ends.

namespace mts::file_index {

enum class Answer { missing, ask };

inline bool is_separator(char c) noexcept { return c == '/' || c == '\\'; }
inline char fold(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

// One part of a path that Windows takes as it is written: no wildcard, short name (~), device, "..",
// or letter outside ASCII, whose upper and lower case only Windows knows.
inline bool is_plain(const char* s, size_t n) noexcept {
    if (n == 0 || n > 200 || s[n - 1] == '.' || s[n - 1] == ' ') return false;
    size_t stem = n;
    for (size_t i = 0; i < n; ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 || c >= 0x7f || std::strchr("~:*?\"<>|$", c)) return false;
        if (c == '.' && stem == n) stem = i;
    }
    while (stem > 0 && s[stem - 1] == ' ') --stem;
    if (stem != 3 && stem != 4) return true;
    char d[5] = {};
    for (size_t i = 0; i < stem; ++i) d[i] = fold(s[i]);
    if (stem == 4) return std::strncmp(d, "com", 3) != 0 && std::strncmp(d, "lpt", 3) != 0;
    return std::strcmp(d, "con") != 0 && std::strcmp(d, "prn") != 0 && std::strcmp(d, "aux") != 0 && std::strcmp(d, "nul") != 0;
}

inline bool is_plain_path(const char* s) noexcept {
    for (;;) {
        size_t n = 0;
        while (s[n] && !is_separator(s[n])) ++n;
        if (!is_plain(s, n)) return false;
        if (!s[n]) return true;
        s += n + 1;
    }
}

// Changes whenever the current folder of the process does: PEB -> ProcessParameters -> CurrentDirectory.Handle.
inline const void* current_folder() noexcept {
    const auto* const parameters = *reinterpret_cast<const uint8_t* const*>(__readgsqword(0x60) + 0x20);
    return *reinterpret_cast<const void* const*>(parameters + 0x48);
}

class Folder {
public:
    struct Entry {
        uint32_t             hash = 0;
        uint32_t             name = 0; // place in names_
        uint32_t             size = 0; // 0 = empty place
        bool                 folder = false;
        std::atomic<Folder*> inside{ nullptr };
    };

    // `path` ends with a separator.
    explicit Folder(const std::wstring& path) {
        struct Found {
            uint32_t name, size;
            bool     folder;
        };
        std::vector<Found> all;
        WIN32_FIND_DATAW   d;
        if (path.size() + 2 > MAX_PATH) return; // stays "not complete"
        const HANDLE h = FindFirstFileExW((path + L'*').c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) return;
        bool good = true;
        do {
            const auto at = static_cast<uint32_t>(names_.size());
            bool       ascii = true;
            for (const wchar_t* c = d.cFileName; *c; ++c) {
                if (*c == 0x0131 || *c == 0x017f || *c == 0x212a) good = false; // these may equal i, s and k
                if (*c >= 0x80) ascii = false;
                else names_ += fold(static_cast<char>(*c));
            }
            if (ascii) all.push_back({ at, static_cast<uint32_t>(names_.size()) - at, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 });
            else names_.resize(at); // cannot be asked for: is_plain() says no
        } while (FindNextFileW(h, &d));
        complete_ = good && GetLastError() == ERROR_NO_MORE_FILES;
        FindClose(h);
        size_t places = 8;
        while (places < all.size() * 2) places *= 2;
        mask_  = static_cast<uint32_t>(places - 1);
        table_ = std::make_unique<Entry[]>(places);
        for (const Found& f : all) {
            const uint32_t h2 = hash(names_.data() + f.name, f.size);
            uint32_t       i  = h2 & mask_;
            while (table_[i].size) i = (i + 1) & mask_;
            table_[i].hash = h2;
            table_[i].name = f.name;
            table_[i].size = f.size;
            table_[i].folder = f.folder;
        }
        count_ = all.size();
        user_  = find("save games", 10) || find("dlc_load.json", 13) || find("continue_game.json", 18);
    }

    bool   complete() const noexcept { return complete_; }
    size_t count() const noexcept { return count_; }
    // The folder with the saves and settings of the user, which changes while the game runs.
    bool   belongs_to_user() const noexcept { return user_; }

    Entry* find(const char* s, size_t n) const noexcept {
        if (!table_) return nullptr;
        const uint32_t h = hash(s, n);
        for (uint32_t i = h & mask_; table_[i].size; i = (i + 1) & mask_) {
            if (table_[i].hash != h || table_[i].size != n) continue;
            const char* const t = names_.data() + table_[i].name;
            size_t k = 0;
            while (k < n && fold(s[k]) == t[k]) ++k;
            if (k == n) return &table_[i];
        }
        return nullptr;
    }

private:
    static uint32_t hash(const char* s, size_t n) noexcept {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<unsigned char>(fold(s[i]))) * 16777619u;
        return h ^ (h >> 15);
    }

    std::string              names_;
    std::unique_ptr<Entry[]> table_;
    uint32_t                 mask_     = 0;
    size_t                   count_    = 0;
    bool                     complete_ = false;
    bool                     user_     = false;
};

struct Totals {
    size_t roots = 0, not_used = 0, folders = 0, incomplete = 0, names = 0;
};

class Index {
public:
    // `root` is the folder as the game keeps it (UTF-8, separator at the end), `name` the path below it.
    Answer look(const char* root, const char* name) {
        if (!root || !is_plain_path(name)) return Answer::ask;
        Root* const r = root_for(root);
        Folder*     f = r ? top(*r) : nullptr;
        if (!f) return Answer::ask;
        for (const char* p = name;;) {
            size_t n = 0;
            while (p[n] && !is_separator(p[n])) ++n;
            if (!f->complete()) return Answer::ask;
            Folder::Entry* const e = f->find(p, n);
            if (!e) return Answer::missing;
            if (!p[n] || !e->folder) return Answer::ask;
            p += n + 1;
            f = e->inside.load(std::memory_order_acquire);
            if (!f) {
                std::wstring path = r->path;
                for (const char* c = name; c < p; ++c) path += is_separator(*c) ? L'\\' : static_cast<wchar_t>(*c);
                f = open(e->inside, path);
            }
        }
    }

    // The full path of a file below `root`. False for folders that are not answered from lists, such as the
    // one with the saves and settings.
    bool full_path(const char* root, const char* name, std::wstring& path) {
        Root* const r = root && name ? root_for(root) : nullptr;
        if (!r || !top(*r)) return false;
        wchar_t   w[1024];
        const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, w, static_cast<int>(std::size(w)));
        if (n < 2) return false;
        path.assign(r->path).append(w, static_cast<size_t>(n - 1));
        for (wchar_t& c : path) c = c == L'/' ? L'\\' : c;
        return true;
    }

    // Somebody writes below this folder: it is not answered from lists from now on.
    void written(const char* root) {
        if (Root* const r = root ? root_for(root) : nullptr) r->off.store(true, std::memory_order_release);
    }

    // Calls f with each folder that is not answered from lists.
    template <class F>
    void not_used(F&& f) {
        const std::unique_lock<std::mutex> g(lock_, std::try_to_lock);
        if (!g) return;
        for (const auto& r : roots_) {
            if (r->off.load()) f(r->text);
        }
    }

    // Also used at the very end, when a thread that is gone may have left the lock taken.
    Totals totals() {
        Totals t;
        if (const std::unique_lock<std::mutex> g(lock_, std::try_to_lock); g) {
            t.roots = roots_.size();
            for (const auto& r : roots_) t.not_used += r->off.load() ? 1u : 0u;
        }
        t.folders    = folders_.load();
        t.incomplete = incomplete_.load();
        t.names      = names_.load();
        return t;
    }

private:
    struct Root {
        const char*          key = nullptr; // where the game keeps the path
        std::string          text;
        std::wstring         path;            // the full path
        const void*          below = nullptr; // `text` is a path below this current folder, nullptr: it is a full path
        std::atomic<Folder*> top{ nullptr };
        std::atomic<bool>    off{ false };
    };
    static constexpr size_t kPlaces = 4096, kTries = 16;

    // nullptr: this folder is not answered from lists.
    Folder* top(Root& r) {
        if (r.off.load(std::memory_order_acquire)) return nullptr;
        Folder* const f = r.below && r.below != current_folder() ? nullptr : open(r.top, r.path); // nullptr: it is somewhere else now
        if (f && !f->belongs_to_user()) return f;
        r.off.store(true, std::memory_order_release);
        return nullptr;
    }

    Folder* open(std::atomic<Folder*>& at, const std::wstring& path) {
        if (Folder* const f = at.load(std::memory_order_acquire)) return f;
        auto    mine = std::make_unique<Folder>(path);
        Folder* seen = nullptr;
        if (!at.compare_exchange_strong(seen, mine.get(), std::memory_order_acq_rel)) return seen; // another thread was faster
        folders_.fetch_add(1, std::memory_order_relaxed);
        names_.fetch_add(mine->count(), std::memory_order_relaxed);
        if (!mine->complete()) incomplete_.fetch_add(1, std::memory_order_relaxed);
        return mine.release();
    }

    static bool set_path(Root& r) {
        const std::string& s    = r.text;
        const int          size = static_cast<int>(s.size());
        if (size < 2 || !is_separator(s.back())) return false;
        const bool full = size >= 4 && s[1] == ':' && is_separator(s[2]);
        if (!full && (is_separator(s[0]) || s.find(':') != std::string::npos)) return false; // depends on the drive
        std::wstring w(s.size(), L'\0');
        w.resize(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), size, w.data(), size)));
        if (w.empty()) return false;
        r.below = full ? nullptr : current_folder();
        r.path.resize(32768);
        r.path.resize(GetFullPathNameW(w.c_str(), 32768, r.path.data(), nullptr));
        r.path.shrink_to_fit();
        return !r.path.empty() && r.path.back() == L'\\';
    }

    Root* root_for(const char* root) {
        const size_t start = (reinterpret_cast<uintptr_t>(root) >> 4) * 0x9e3779b97f4a7c15ull >> 52;
        for (size_t i = 0; i < kTries; ++i) {
            Root* const r = places_[(start + i) % kPlaces].load(std::memory_order_acquire);
            if (!r) break;
            if (r->key == root) {
                if (r->text == root) return r;
                break; // the memory was used again for another folder
            }
        }
        std::lock_guard<std::mutex> g(lock_);
        for (size_t i = 0; i < kTries; ++i) {
            auto&       place = places_[(start + i) % kPlaces];
            Root* const r     = place.load(std::memory_order_acquire);
            if (r && r->key != root) continue;
            if (r && r->text == root) return r;
            auto n  = std::make_unique<Root>();
            n->key  = root;
            n->text = root;
            if (!set_path(*n)) n->off = true;
            place.store(n.get(), std::memory_order_release);
            roots_.push_back(std::move(n));
            return roots_.back().get();
        }
        return nullptr;
    }

    std::atomic<Root*>                 places_[kPlaces] = {};
    std::mutex                         lock_;
    std::vector<std::unique_ptr<Root>> roots_;
    std::atomic<size_t>                folders_{ 0 }, incomplete_{ 0 }, names_{ 0 };
};

} // namespace mts::file_index
