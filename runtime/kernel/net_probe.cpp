// Online probe: what the title asks of Xbox Live and of Konami's servers when
// the player opens an online mode. Those servers are gone, so nothing here
// answers like them; every call is logged ("probe: ...") and then refused, so
// the title shows its own connection error instead of waiting.
//
// PES18_ONLINE_PROBE=1 (the launcher's "ทดสอบออนไลน์" setting) also reports the
// player as signed in to Live (xam.cpp's WhoIs, net.cpp's XNADDR flags), which
// is what makes the title try its online path at all. Without it these calls
// still log but answer as the generated stubs did (0), and the player stays
// signed in locally only.
#include <ppc_recomp_shared.h>
#include "kernel.h"
#include "../guest.h"
#include "../log.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
    std::atomic<int> g_lines{ 0 };
    constexpr int kMaxLines = 1500;
    std::atomic<uint32_t> g_nextHandle{ 0x7E000100 };

    bool Room() { return g_lines.fetch_add(1, std::memory_order_relaxed) < kMaxLines; }

    // A guest C string, at most `max` bytes, printable ASCII only.
    std::string Text(uint32_t addr, size_t max = 300, int64_t len = -1)
    {
        if (!addr) return "(null)";
        const char* p = GuestPtr<const char>(addr);
        std::string out;
        for (size_t i = 0; i < max && (len < 0 ? p[i] != 0 : int64_t(i) < len); ++i)
        {
            const unsigned char c = static_cast<unsigned char>(p[i]);
            if (c == '\r') continue;
            if (c == '\n') { out += " | "; continue; }
            out += (c >= 32 && c < 127) ? char(c) : '.';
        }
        return out;
    }

    std::string Hex(uint32_t addr, uint32_t size, uint32_t max = 64)
    {
        if (!addr || !size) return "";
        const uint8_t* p = GuestPtr<const uint8_t>(addr);
        std::string out;
        char b[4];
        for (uint32_t i = 0; i < size && i < max; ++i) { std::snprintf(b, sizeof b, "%02x", p[i]); out += b; }
        if (size > max) out += "..";
        return out;
    }

    uint32_t NewHandle() { return g_nextHandle.fetch_add(1, std::memory_order_relaxed); }
}

bool kernel::OnlineProbe()
{
    static const bool on = [] {
        const char* v = std::getenv("PES18_ONLINE_PROBE");
        const bool yes = v && v[0] == '1';
        if (yes) LOGI("probe: online probe on: the player is reported signed in to Live; online calls are logged and refused");
        return yes;
    }();
    return on;
}

void kernel::ProbeLog(const char* what)
{
    if (Room()) LOGI("probe: %s", what);
}

// ---- XHttp (NetDll_: r3 is the network interface, the API's arguments follow)

// (xnc, reserved, params)
PPC_FUNC(__imp__NetDll_XHttpStartup)
{
    if (Room()) LOGI("probe: XHttpStartup");
    ctx.r3.u64 = kernel::OnlineProbe() ? 1 : 0;
}

PPC_FUNC(__imp__NetDll_XHttpShutdown)
{
    if (Room()) LOGI("probe: XHttpShutdown");
    ctx.r3.u64 = 1;
}

// (xnc, userAgent, accessType, proxy, bypass, flags) -> session
PPC_FUNC(__imp__NetDll_XHttpOpen)
{
    const uint32_t h = kernel::OnlineProbe() ? NewHandle() : 0;
    if (Room()) LOGI("probe: XHttpOpen agent '%s' access %u flags %08x -> %08x",
                     Text(ctx.r4.u32).c_str(), ctx.r5.u32, ctx.r8.u32, h);
    ctx.r3.u64 = h;
}

// (xnc, session, server, port, flags) -> connection
PPC_FUNC(__imp__NetDll_XHttpConnect)
{
    const uint32_t h = kernel::OnlineProbe() ? NewHandle() : 0;
    if (Room()) LOGI("probe: XHttpConnect server '%s' port %u flags %08x -> %08x",
                     Text(ctx.r5.u32).c_str(), ctx.r6.u32 & 0xFFFF, ctx.r7.u32, h);
    ctx.r3.u64 = h;
}

// (xnc, connection, verb, object, version, referrer, acceptTypes, flags) -> request
PPC_FUNC(__imp__NetDll_XHttpOpenRequest)
{
    const uint32_t h = kernel::OnlineProbe() ? NewHandle() : 0;
    if (Room()) LOGI("probe: XHttpOpenRequest %s '%s' %s flags %08x -> %08x",
                     ctx.r5.u32 ? Text(ctx.r5.u32, 16).c_str() : "GET", Text(ctx.r6.u32, 400).c_str(),
                     ctx.r7.u32 ? Text(ctx.r7.u32, 16).c_str() : "", ctx.r10.u32, h);
    ctx.r3.u64 = h;
}

// (xnc, request, headers, headersLength, optional, optionalLength, totalLength, context)
// Refused: there is no server to send to.
PPC_FUNC(__imp__NetDll_XHttpSendRequest)
{
    if (Room())
    {
        const int64_t hl = ctx.r6.u32 == 0xFFFFFFFFu ? -1 : int64_t(ctx.r6.u32);
        LOGI("probe: XHttpSendRequest req %08x headers '%s' body %u/%u bytes %s", ctx.r4.u32,
             Text(ctx.r5.u32, 600, hl).c_str(), ctx.r8.u32, ctx.r9.u32, Hex(ctx.r7.u32, ctx.r8.u32, 96).c_str());
        if (ctx.r7.u32 && ctx.r8.u32 && Room())
            LOGI("probe:   body as text '%s'", Text(ctx.r7.u32, 400, ctx.r8.u32).c_str());
    }
    ctx.r3.u64 = 0;
}

// (xnc, url, urlLength, flags, components)
PPC_FUNC(__imp__NetDll_XHttpCrackUrl)
{
    const int64_t len = ctx.r5.u32 ? int64_t(ctx.r5.u32) : -1;
    if (Room()) LOGI("probe: XHttpCrackUrl '%s'", Text(ctx.r4.u32, 400, len).c_str());
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__NetDll_XHttpSetOption)
{
    if (Room()) LOGI("probe: XHttpSetOption handle %08x option %u value %08x/%u", ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
    ctx.r3.u64 = 1;
}

PPC_FUNC(__imp__NetDll_XHttpSetStatusCallback)
{
    if (Room()) LOGI("probe: XHttpSetStatusCallback handle %08x callback %08x flags %08x", ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
    ctx.r3.u64 = 0;   // the previous callback: none
}

PPC_FUNC(__imp__NetDll_XHttpDoWork)       { ctx.r3.u64 = 1; }
PPC_FUNC(__imp__NetDll_XHttpCloseHandle)  { ctx.r3.u64 = 1; }

PPC_FUNC(__imp__NetDll_XHttpReceiveResponse)
{
    if (Room()) LOGI("probe: XHttpReceiveResponse req %08x", ctx.r4.u32);
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__NetDll_XHttpQueryHeaders)
{
    if (Room()) LOGI("probe: XHttpQueryHeaders req %08x info %08x", ctx.r4.u32, ctx.r5.u32);
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__NetDll_XHttpReadData)
{
    if (Room()) LOGI("probe: XHttpReadData req %08x", ctx.r4.u32);
    ctx.r3.u64 = 0;
}

// ---- Live logon and the title's server ticket

// (xnc) -> logon status
PPC_FUNC(__imp__NetDll_XnpLogonGetStatus)
{
    if (Room()) LOGI("probe: XnpLogonGetStatus r4 %08x r5 %08x", ctx.r4.u32, ctx.r5.u32);
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__XampXAuthStartup)
{
    if (Room()) LOGI("probe: XAuthStartup r3 %08x r4 %08x", ctx.r3.u32, ctx.r4.u32);
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__XampXAuthShutdown)
{
    if (Room()) LOGI("probe: XAuthShutdown");
    ctx.r3.u64 = 0;
}

// The Xbox Live ticket a title shows its own servers. There is none to give.
PPC_FUNC(__imp__XampXAuthGetTitleBuffer)
{
    if (Room()) LOGI("probe: XAuthGetTitleBuffer r3 %08x r4 %08x r5 %08x r6 %08x r7 %08x '%s'",
                     ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, Text(ctx.r3.u32, 120).c_str());
    ctx.r3.u64 = kernel::OnlineProbe() ? 0x80004005u : 0;   // E_FAIL
}
