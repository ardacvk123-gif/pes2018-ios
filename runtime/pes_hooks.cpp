// Hooks that make PES 2017 behave on a phone (as opposed to pes_debug.cpp's probes).
#include <ppc_recomp_shared.h>
#include "title.h"
#include "guest.h"
#include "log.h"
#include "crash.h"
#include "kernel/kernel.h"
#include <cstring>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <string>
#include "gpu/gpu.h"
#include <atomic>
#include <chrono>
#include <thread>

// D3D's fence poll (sub_82417C38; r3 -> { device, ?, last-seen retired, time }).
// It answers "still waiting" (1) until the word at [*(device+11024)] -- written by
// the command processor's end-of-pipe event -- reaches the fence, and the caller
// loops straight back into it. On the console that spin is free; here it ran the
// main thread at 100% of a big core, 40% of it in clock_gettime for the title's
// own timeout arithmetic, to wait out the 16 ms the GPU needs for a frame. When
// the answer is "still waiting", give the processor away first: the GPU thread
// that will move the word gets it, and the phone stays cool.
GUEST_HOOK(82417C38)
{
    GUEST_ORIG(82417C38)(ctx, base);
    if (ctx.r3.u32 == 1)
    {
        // A yield costs a syscall; a very short sleep lets the core idle. Short
        // enough that the frame is not delayed by it (the fence moves in ms).
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

// Intro/ProcInstall, the step after the first-run language screens, is a four-state
// machine (object+88). It asks the install manager (a global, sub_831BB030) whether a
// job is running: if there is one it goes to state 3, which sends the "proceed" event
// and the flow carries on to the data-pack steps and the main menu; if there is none it
// goes 0 -> 1 -> 2, and state 2 sets the main loop's exit flag -- the title ends itself.
// No install job is ever started here, so every first run quit to the launcher and the
// next one began at the first-run screens again (nothing is saved). Starting at state 3
// skips the quit and reaches TopMenu.
GUEST_HOOK(82FDDB20)
{
    const uint32_t self = ctx.r3.u32;
    if (*GuestPtr<be32>(self + 88) == 0) *GuestPtr<be32>(self + 88) = 3;
    GUEST_ORIG(82FDDB20)(ctx, base);
}

// The first-run flow reaches Intro/ProcInstall without ever running
// FirstFlow/ProcSystemDataSave, so no system data is created and the flow repeats on
// every launch. On the console the install step is where the title ends and is run
// again; here the procedure that makes the save is asked for in its place, once.
// (Its save is data.tmp, renamed to data.bin: NtSetInformationFile's rename.) The next
// launch then finds the package by enumerating (XamContentCreateEnumerator).
namespace
{
    std::string GuestString16(uint32_t address)
    {
        if (!address) return {};
        const uint32_t size = *GuestPtr<be32>(address + 16), capacity = *GuestPtr<be32>(address + 20);
        if (size > 256) return {};
        const uint32_t data = capacity >= 16 ? uint32_t(*GuestPtr<be32>(address)) : address;
        return std::string(reinterpret_cast<const char*>(guest::Base() + data), size);
    }
}

GUEST_HOOK(82F9CCE8)
{
    static std::atomic<int> once{ 0 }, logged{ 0 };
    const std::string name = GuestString16(ctx.r5.u32);
    if (logged++ < 400)
        LOGW("procedure: %s (from %08X on '%s')", name.c_str(), uint32_t(ctx.lr), crash::CurrentThreadName());
    if (name == "Intro/ProcInstall" && once++ == 0)
    {
        const char text[] = "FirstFlow/ProcSystemDataSave";
        const uint32_t buffer = kernel::AllocateGuest(64, 16);
        std::memcpy(guest::Base() + buffer, text, sizeof text);
        *GuestPtr<be32>(ctx.r5.u32 + 0) = buffer;
        *GuestPtr<be32>(ctx.r5.u32 + 16) = uint32_t(sizeof text - 1);
        *GuestPtr<be32>(ctx.r5.u32 + 20) = 63;
    }
    GUEST_ORIG(82F9CCE8)(ctx, base);
}


// DIAGNOSTIC (build 185): the DLC / data-pack loader is a thread pool whose
// routine is 832A4678 (thread 2 is named SystemDlcManager; the rest are its
// workers). On an "additional data pack" patch -- one that ships its own
// DpFileList.bin declaring new LP-style slots -- the pool deadlocks before the
// intro: the manager dispatches a few jobs then waits on a semaphore that is
// never released, and the workers spin forever. To see the pool's shared
// state, record each pool thread's start context (r3) and dump its first words
// here; renderer_resolve's once-a-second poll then re-dumps the same blocks
// while the scene is frozen, so a stuck count / empty queue / held lock shows.
extern "C" { std::atomic<uint32_t> g_dlcCtx[8] = {}; }   // distinct 832A4678 start contexts, dumped by renderer_resolve (C linkage so renderer_resolve's namespace can reach it)
GUEST_HOOK(832A4678)
{
    const uint32_t arg = ctx.r3.u32;
    static std::atomic<int> logged{ 0 };
    bool known = false;
    for (int i = 0; i < 8; i++) if (g_dlcCtx[i].load() == arg) { known = true; break; }
    if (!known && arg)
        for (int i = 0; i < 8; i++) { uint32_t z = 0; if (g_dlcCtx[i].compare_exchange_strong(z, arg)) break; }
    if (logged++ < 40)
    {
        auto w = [&](uint32_t a) -> uint32_t { return a ? uint32_t(*GuestPtr<be32>(a)) : 0; };
        LOGW("dlc-pool-start: ctx %08X on '%s' [ctx..]= %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X",
             arg, crash::CurrentThreadName(),
             w(arg), w(arg + 4), w(arg + 8), w(arg + 12), w(arg + 16), w(arg + 20),
             w(arg + 24), w(arg + 28), w(arg + 32), w(arg + 36), w(arg + 40), w(arg + 44));
    }
    GUEST_ORIG(832A4678)(ctx, base);
}

// D3D's ring kicks (they store CP_RB_WPTR). See gpu::WaitAfterKick: while kits
// are being composed, the CPU waits for the command processor after each kick,
// so a resolve's write-back lands before the title reuses its memory.
GUEST_HOOK(824164B8)
{
    GUEST_ORIG(824164B8)(ctx, base);
    gpu::WaitAfterKick();
}
GUEST_HOOK(8242CCF8)
{
    GUEST_ORIG(8242CCF8)(ctx, base);
    gpu::WaitAfterKick();
}

// The title's heap is dlmalloc (free is sub_825B9178: r3 the mstate, r4 the
// block). With the Thai text and the Elite Soccer packs together, something
// writes past the end of a block and the next free or malloc walks a broken
// chunk header (a crash in free, or malloc looping for ever with the heap lock
// held). Check each block as it is freed: its own header, and the header of the
// block after it, which is where an overrun lands. When one is broken, log the
// bytes around it once or a few times: the text that ran over is in there.
namespace
{
    std::atomic<int> g_heapReports{ 0 };

    void DumpGuestBytes(const char* what, uint32_t from, uint32_t length)
    {
        LOGW("heap-check: %s %08X..%08X", what, from, from + length);
        for (uint32_t row = 0; row < length; row += 16)
        {
            char hex[16 * 3 + 1] = {}, text[17] = {};
            for (uint32_t i = 0; i < 16; i++)
            {
                const uint8_t b = *GuestPtr<uint8_t>(from + row + i);
                std::snprintf(hex + i * 3, 4, "%02X ", b);
                text[i] = (b >= 0x20 && b < 0x7F) ? char(b) : '.';
            }
            LOGW("heap-check:   %08X  %s %s", from + row, hex, text);
        }
    }

    bool PlausibleChunk(uint32_t head, uint32_t p)
    {
        const uint32_t size = head & ~7u;
        return (head & 2) && size >= 16 && size < 0x10000000u && (size & 7) == 0
            && uint64_t(p) + size < 0xFFFF0000ull;
    }
}

// Small blocks get 8 spare bytes at their end, filled with a pattern, and
// who asked for each one is remembered. A text that runs a few bytes past
// its block (what the broken headers above showed: "_2" written over the next
// header) lands in the spare bytes instead of the next block, and the free
// below names the code that allocated the block it overran.
namespace
{
    constexpr uint32_t kPad = 8;
    constexpr uint8_t kPadByte = 0xFD;
    constexpr uint32_t kPadUpTo = 64;
    struct SmallBlock { uint32_t size, chunk, lr, lr2; };
    std::mutex g_smallLock;
    std::unordered_map<uint32_t, SmallBlock> g_small;
    std::atomic<int> g_padReports{ 0 };
}

GUEST_HOOK(825B49C8)
{
    const uint32_t size = ctx.r4.u32;
    const bool pad = size > 0 && size <= kPadUpTo;
    const uint32_t lr = uint32_t(ctx.lr);
    uint32_t lr2 = 0;
    if (pad)
    {
        ctx.r4.u64 = size + kPad;
        const uint32_t up = *GuestPtr<be32>(ctx.r1.u32);
        if (up > ctx.r1.u32 && up < 0xFFFF0000u) lr2 = *GuestPtr<be32>(up - 8);
    }
    GUEST_ORIG(825B49C8)(ctx, base);
    const uint32_t mem = ctx.r3.u32;
    if (!pad || mem < 0x10000 || mem >= 0xFFFF0000u) return;
    const uint32_t head = *GuestPtr<be32>(mem - 8 + 4);
    if ((head & 3) == 0) return;
    std::memset(GuestPtr<uint8_t>(mem + size), kPadByte, kPad);
    static std::atomic<bool> said{ false };
    if (!said.exchange(true)) LOGI("heap-check: blocks of up to %u bytes get %u spare bytes", kPadUpTo, kPad);
    std::lock_guard g(g_smallLock);
    g_small[mem] = { size, head & ~7u, lr, lr2 };
}

GUEST_HOOK(825B9178)
{
    const uint32_t mem = ctx.r4.u32;
    if (mem >= 0x10000 && mem < 0xFFFF0000u && g_heapReports.load(std::memory_order_relaxed) < 4)
    {
        const uint32_t p = mem - 8;
        const uint32_t head = *GuestPtr<be32>(p + 4);
        const char* problem = nullptr;
        uint32_t next = 0;
        if ((head & 3) == 0) {}   // a block the heap mapped on its own: no neighbour to check
        else if (!PlausibleChunk(head, p)) problem = "the freed block's own header is broken";
        else
        {
            next = p + (head & ~7u);
            const uint32_t nextHead = *GuestPtr<be32>(next + 4);
            // The block after an in-use block must say its predecessor is in use,
            // and have a sane size unless it is the top chunk (any size is fine there).
            if (!(nextHead & 1)) problem = "the next block says this one is free";
            else if ((nextHead & ~7u) > 0x10000000u) problem = "the next block's size is broken";
        }
        if (problem && g_heapReports.fetch_add(1) < 4)
        {
            LOGW("heap-check: free(%08X) from %08X: %s (head %08X, mstate %08X)", mem, uint32_t(ctx.lr),
                 problem, head, ctx.r3.u32);
            char line[300]; int at = std::snprintf(line, sizeof line, "%08X", uint32_t(ctx.lr));
            uint32_t frame = ctx.r1.u32;
            for (int i = 0; i < 12 && frame; i++)
            {
                const uint32_t up = *GuestPtr<be32>(frame);
                if (!up || up <= frame) break;
                at += std::snprintf(line + at, sizeof line - at, " <- %08X", uint32_t(*GuestPtr<be32>(up - 8)));
                frame = up;
            }
            LOGW("heap-check: callers %s", line);
            DumpGuestBytes("before and at the freed block", p - 160, 192);
            if (next && (head & ~7u) <= 4096)
                DumpGuestBytes("the freed block's end and the next header", next - 64, 96);
        }
    }
    // A padded block (see the malloc hook below): its 8 spare bytes must still
    // hold the pattern written there when it was handed out.
    {
        const uint32_t mem = ctx.r4.u32;
        SmallBlock block{};
        bool known = false;
        {
            std::lock_guard g(g_smallLock);
            auto it = g_small.find(mem);
            if (it != g_small.end()) { block = it->second; known = true; g_small.erase(it); }
        }
        if (known && mem >= 0x10000 && mem < 0xFFFF0000u &&
            (uint32_t(*GuestPtr<be32>(mem - 8 + 4)) & ~7u) == block.chunk)
        {
            uint32_t ran = 0;
            for (uint32_t i = 0; i < kPad; i++)
                if (*GuestPtr<uint8_t>(mem + block.size + i) != kPadByte) ran = i + 1;
            if (ran && g_padReports.fetch_add(1) < 8)
            {
                LOGW("heap-check: a %u-byte block at %08X was written %u byte(s) past its end; "
                     "allocated from %08X <- %08X, freed from %08X (mstate %08X)",
                     block.size, mem, ran, block.lr, block.lr2, uint32_t(ctx.lr), ctx.r3.u32);
                DumpGuestBytes("the block and its spare bytes", mem - 8, (block.size + kPad + 8 + 15) & ~15u);
            }
        }
    }
    GUEST_ORIG(825B9178)(ctx, base);
}
