#pragma once

#include <cstdint>

// ============================================================================
// MTS_MIDTICK_FAST_DENY (lab addition, default 0)
// ============================================================================
// Problem: ShouldRenderMidTick (0x002e8390) is asked about 50,000 times per game
// day. With MTS_MIDTICK_RENDER_HZ set, the answer is certain to be "no" for a
// whole interval after each mid-tick frame, yet every call first ran both render
// pre-gates. s6_eval_live_pace() calls GetForegroundWindow/GetCursorPos without a
// time limit, so those calls reached the Windows kernel each time.
//
// Evidence: K01 profile (2857.02-05, 294 samples): 15 of 294 main-thread samples
// (5.1%) sat in win32u.dll directly below 0x002e8540, the only caller.
//
// Change: ask the Hz gate first. When it refuses, remember the CPU time stamp at
// which it can next say "yes" and answer "no" from that alone until then.
//
// What differs from the switch being off: the pre-gates also notice mouse and
// camera movement. Inside a tick they now do so when the Hz gate opens (at most
// one interval later) instead of on every call. Frames outside ticks still check
// every time. No simulation state is read or written.
// ============================================================================

namespace mts {

struct MidTickQuietWindow {
    uint64_t base_tsc     = 0;
    int64_t  base_qpc     = 0;
    int64_t  min_calib    = 0; // QPC ticks needed before the TSC rate is trusted
    uint64_t until_tsc    = 0;
    uint64_t window_ticks = 0;

    void start(uint64_t tsc, int64_t qpc, int64_t qpc_freq) noexcept {
        base_tsc     = tsc;
        base_qpc     = qpc;
        min_calib    = qpc_freq / 4; // 250 ms
        until_tsc    = 0;
        window_ticks = 0;
    }

    // Compares the distance, not the raw value: the time stamp counter restarts
    // near zero after sleep, and a plain "tsc < until" would then stay quiet for hours.
    bool is_quiet(uint64_t tsc) const noexcept {
        return (until_tsc - tsc - 1u) < window_ticks;
    }

    void arm(uint64_t tsc, int64_t now_qpc, int64_t deadline_qpc) noexcept {
        if (tsc <= base_tsc || now_qpc <= base_qpc) {
            base_tsc     = tsc;
            base_qpc     = now_qpc;
            window_ticks = 0;
            return;
        }
        if ((now_qpc - base_qpc) < min_calib || deadline_qpc <= now_qpc) {
            window_ticks = 0;
            return;
        }
        const double rate = static_cast<double>(tsc - base_tsc) / static_cast<double>(now_qpc - base_qpc);
        window_ticks = static_cast<uint64_t>(static_cast<double>(deadline_qpc - now_qpc) * rate);
        until_tsc    = tsc + window_ticks;
    }
};

} // namespace mts
