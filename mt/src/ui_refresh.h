#pragma once

#include <cstddef>
#include <cstdint>

namespace mts {

// When may a part of the interface keep what it shows for a little longer?
//
// The answer only ever depends on time and on what the player does, never on the game, and a
// refresh that is left out is made up for by the next one. Times are milliseconds of any steady clock.
// Header only on purpose: opt_ui_refresh installs it, the tests drive it with a made-up clock.
struct UiRefresh {
    // What the player is doing, at most kPollMs old.
    struct Input {
        bool used      = false; // a key or a mouse button went up or down since the last look, or is a button held
        bool over_list = false; // the cursor is over the part of the window where the list is
    };
    using ReadInput = Input (*)();

    static constexpr double kPollMs      = 10.0;
    static constexpr double kAfterUse    = 500.0; // the original pace for this long after a key or a click
    static constexpr double kOriginalGap = 90.0;  // the game itself waits 100 ms between two refreshes of the list

    ReadInput read_input = nullptr;
    double    list_ms    = 0.0; // 0: as the original
    double    button_ms  = 0.0;

    // Before each frame's update of the list. `stamp` is the time of its last refresh as the game
    // keeps it; the game or a mod may reset it to ask for a refresh, so any other value is let through.
    bool skip_list(double stamp, double now) noexcept {
        if (list_ms <= 0.0) return false;
        look(now);
        const double age = now - list_at_;
        if (stamp != list_stamp_ || age < kOriginalGap || age >= list_ms || input_.over_list || in_use(now)) return false;
        ++list_skipped;
        return true;
    }

    // After the update has run.
    void list_ran(double stamp, double now) noexcept {
        if (stamp == list_stamp_) return; // it was not due
        list_stamp_ = stamp;
        list_at_    = now;
        ++list_runs;
    }

    // Before the game goes through all buttons added by mods, once per frame.
    bool skip_buttons(double now) noexcept {
        if (button_ms <= 0.0) return false;
        look(now);
        const double age = now - buttons_at_;
        if (!new_button_ && age >= 0.0 && age < button_ms && !in_use(now)) {
            ++button_skipped;
            return true;
        }
        new_button_ = false;
        buttons_at_ = now;
        ++button_runs;
        return false;
    }

    // A button was created: it has shown nothing yet, so the next round must not be left out.
    void button_created() noexcept { new_button_ = true; }

    uint64_t list_runs = 0, list_skipped = 0, button_runs = 0, button_skipped = 0;

private:
    static constexpr double kLongAgo = -1e18;

    void look(double now) noexcept {
        if (!read_input || (now >= looked_at_ && now - looked_at_ < kPollMs)) return;
        looked_at_ = now;
        input_     = read_input();
        if (input_.used) used_at_ = now;
    }

    bool in_use(double now) const noexcept { return now - used_at_ < kAfterUse; }

    Input  input_{};
    double looked_at_  = kLongAgo;
    double used_at_    = kLongAgo;
    double list_stamp_ = -1.0;
    double list_at_    = kLongAgo;
    double buttons_at_ = kLongAgo;
    bool   new_button_ = false;
};
inline UiRefresh g_ui_refresh;

} // namespace mts
