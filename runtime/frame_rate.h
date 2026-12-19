#pragma once
// PES17_FPS_LIMIT: how many frames a second the title draws at most.
//
// Unset or 60 is the console's pacing: D3D retires a frame at the display's
// blank and the title's own limiter (com_maxfps) is at its 60. Any other
// number takes the title off the blank the way the console's D3D offers it
// (d3d_hooks.cpp), with that number as com_maxfps; 0 is no limit. The title's
// limiter counts whole milliseconds a frame, so the rate it keeps is 1000
// over a whole number: 120 gives 125, 144 gives 166.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include "env.h"

namespace frame_rate
{
    constexpr uint32_t kConsole = 60;

    // com_maxfps: 0 is no limit, and 1000 is the most the title takes.
    inline uint32_t Limit()
    {
        static const uint32_t limit = uint32_t(std::min<uint64_t>(env::Number("PES17_FPS_LIMIT", kConsole), 1000));
        return limit;
    }

    // Under the console's 60 there is no present hook to take the title off the
    // blank (T_D3D_Present is not located for this title), so the limit is kept
    // where the title submits a frame: VdSwap waits until enough of the guest's
    // blanks have gone by since the last swap (two at 30). Counted in blanks,
    // not on a clock of its own: a 33.3 ms clock beside the 16.7 ms blank
    // drifted across it, and every so often a frame waited a blank too many
    // (50 ms) and the next caught up (17 ms), a judder in a 30 fps match.
    // `blanks` reads the guest's blank count. Called from the thread that swaps.
    // Set while the phone is hot (iOS thermal state serious or worse, with the
    // launcher's heat protection on): a 60 fps game is held to 30 until it cools.
    // A phone that throttles cannot keep 60 and swings between 30 and 60, which
    // judders far more than a steady 30.
    inline std::atomic<bool>& Hot() { static std::atomic<bool> hot{ false }; return hot; }

    template<class Blanks>
    inline void PaceSwap(Blanks blanks)
    {
        uint32_t limit = Limit();
        if ((limit == 0 || limit >= kConsole) && Hot().load(std::memory_order_relaxed)) limit = 30;
        if (limit == 0 || limit >= kConsole) return;
        const uint64_t every = std::max<uint64_t>(1, (kConsole + limit / 2) / limit);
        static uint64_t last = 0;
        if (last)
        {
            const auto giveUp = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
            while (blanks() < last + every && std::chrono::steady_clock::now() < giveUp)
                std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
        // A frame that ran long does not owe the ones it missed.
        last = blanks();
    }

    // Frames are retired at the blank, one a blank, as on the console.
    inline bool Console() { return Limit() == kConsole; }
}
