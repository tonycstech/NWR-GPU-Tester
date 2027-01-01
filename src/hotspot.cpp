// The RTX 50 hot spot, asked from NVIDIA's own display driver. NVAPI and NVML hide this
// sensor on RTX 50 cards. On an RTX 5080 the highest entry followed GPU-Z within about 1 degree.
//
// It opens \\.\NvAdminDevice, the door nvidia-smi and CUDA use (administrators only), and sends the
// driver one kind of request that matters: NV2080_CTRL_CMD_GPU_EXEC_REG_OPS with READ_32 entries.
// There is no write entry anywhere in this file, and no driver of our own.
//
// Packet layout: nvdriver-windows (MIT). Request and sensor registers: nvidia-gpu-sensors (MIT).
#include "common.h"
#include <cstring>
#include <algorithm>
#include <functional>

#ifndef HOT_OPEN                                    // the test program replaces these three
#define HOT_OPEN() CreateFileW(L"\\\\.\\NvAdminDevice", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr)
#define HOT_IO DeviceIoControl
#define HOT_WAIT 1000
#endif

namespace {
typedef uint32_t u32; typedef uint64_t u64;
struct Head { u32 sig, version, size, client, id, r0[3], context, r1[3]; };
struct Alloc21 { u32 root, parent, object, cls; u64 params; u32 status, pad; };
struct AllocIn { u32 root, parent, object, cls, size, status; };
struct Free { u32 root, parent, object, status; };
struct Control { u32 client, object, cmd, flags; u64 params; u32 size, status; };
struct RegOp { uint8_t op, type, status, quad; u32 group, subGroup, offset, hi, lo, maskHi, maskLo; };
struct RegOps { u32 client, channel, nonTransactional, r[2], count; u64 ops; u32 routeFlags, pad; u64 route; };
static_assert(sizeof(Head) == 48 && sizeof(Alloc21) == 32 && sizeof(AllocIn) == 24 && sizeof(Free) == 16 && sizeof(Control) == 32 && sizeof(RegOp) == 32 && sizeof(RegOps) == 48, "packet layout");

const u32 DEV = 0x4E575201, SUB = 0x4E575202, FIRST = 0xAD0A80, COUNT = 32;

struct Door {
    HANDLE h = INVALID_HANDLE_VALUE; u32 adapter = 0, client = 0; DWORD err = 0;
    ~Door() { shut(); }
    void shut() {
        if (client) { Free f = { client, client, client, 0 }; send(0x0500000C, f); client = 0; }
        if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); h = INVALID_HANDLE_VALUE; }
    }
    // Sends one packet and copies the answer back. False when the driver did not take it.
    template <class T> bool send(u32 id, T& body, void* extra = nullptr, u32 extraSize = 0) {
        u32 n = sizeof(Head) + sizeof(T) + extraSize; std::vector<unsigned char> b(12 + n);
        u32 front[3] = { adapter, 0, n }; memcpy(&b[0], front, 12);
        Head k = { 0x4E564441, 0x00010002, n, 0x4E562A2A, id, {}, 0, {} }; memcpy(&b[12], &k, sizeof k);
        memcpy(&b[12 + sizeof k], &body, sizeof body); if (extraSize) memcpy(&b[12 + sizeof k + sizeof body], extra, extraSize);
        DWORD got = 0; err = 0;
        if (!HOT_IO(h, 0x08DE0008, &b[0], (DWORD)b.size(), &b[0], (DWORD)b.size(), &got, nullptr)) { err = GetLastError(); return false; }
        memcpy(&k, &b[12], sizeof k); memcpy(&body, &b[12 + sizeof k], sizeof body); if (extraSize) memcpy(extra, &b[12 + sizeof k + sizeof body], extraSize);
        if ((int)k.r1[2] < 1) { err = 0x10000u | (k.r1[2] & 0xFFFF); return false; }        // the driver refused the packet
        return true;
    }
    // Returns the driver's status, 0 = good.
    u32 control(u32 cmd, void* params, u32 size) { Control c = { client, SUB, cmd, 0, (u64)(uintptr_t)params, size, 0 }; return send(0x05000024, c) ? c.status : 0xFFFFFFFF; }
    u32 alloc(u32 parent, u32 object, u32 cls, void* params, u32 size) { AllocIn a = { client, parent, object, cls, size, 0 }; return send(0x0500002A, a, params, size) ? a.status : 0xFFFFFFFF; }
    u32 read(const u32* at, u32 n, u32* out, uint8_t* state) {
        RegOp o[COUNT] = {}; if (!n || n > COUNT) return 0xFFFFFFFE;
        for (u32 i = 0; i < n; i++) o[i].offset = at[i];           // op 0 = READ_32, type 0 = global
        RegOps p = {}; p.nonTransactional = 1; p.count = n; p.ops = (u64)(uintptr_t)o;
        u32 s = control(0x20800122, &p, sizeof p); for (u32 i = 0; i < n; i++) { out[i] = o[i].lo; state[i] = o[i].status; } return s;
    }
    bool refused = false;                          // Windows wants an administrator
    // Opens a session on the card. Returns what went wrong, or nothing.
    template <class F> std::wstring begin(int bus, F line) {
        line(L"1. Opening the driver's administrator door"); h = HOT_OPEN();
        if (h == INVALID_HANDLE_VALUE) { DWORD e = GetLastError(); line(fmt(L"   Windows error %u", e)); refused = e == 5; return std::wstring(e == 5 ? L"Windows refused. Start the program with \"Run as administrator\"" : L"This NVIDIA driver has no such door"); }

        line(L"2. Asking for the list of cards"); std::vector<u32> ids;
        for (u32 mode = 1; mode <= 2; mode++) {
            u32 in[34] = { mode }, out[34] = {}; DWORD got = 0;
            if (!HOT_IO(h, 0x08DE0004, in, sizeof in, out, sizeof out, &got, nullptr)) { line(fmt(L"   mode %u: Windows error %u", mode, GetLastError())); continue; }
            for (u32 i = 0; i < out[1] && i < 32; i++) { line(fmt(L"   mode %u: card %04X", mode, out[2 + i])); ids.push_back(out[2 + i]); }
        }
        bool found = false; for (u32 i : ids) if (!found && (int)((i >> 8) & 255) == bus) { adapter = i; found = true; }
        if (!found) return std::wstring(fmt(L"The driver does not list the card on bus %d", bus));

        line(L"3. Opening a session"); u32 given = 0; Alloc21 a = { 0, 0, 0, 0x41, (u64)(uintptr_t)&given, 0, 0 };
        if (!send(0x05000003, a)) return std::wstring(fmt(L"The driver did not take the packet (%X)", err));
        client = given ? given : a.root ? a.root : a.object; line(fmt(L"   status %X", a.status)); if (a.status || !client) { client = 0; return std::wstring(L"The driver did not open a session"); }

        line(L"4. Choosing the card"); bool mine = false;
        for (u32 n = 0; n < ids.size() && n < 8 && !mine; n++) {
            unsigned char dp[56] = {}, sp[4] = {}; memcpy(dp, &n, 4);
            u32 s = alloc(client, DEV, 0x80, dp, sizeof dp); if (s) { line(fmt(L"   number %u: status %X (%X)", n, s, err)); continue; }
            s = alloc(DEV, SUB, 0x2080, sp, sizeof sp); u32 id = 0, s2 = s ? s : control(0x20800142, &id, 4);
            line(fmt(L"   number %u: status %X, %X, card %04X", n, s, s2, id)); mine = !s2 && id == adapter;
            if (!mine) { Free r = { client, client, DEV, 0 }; send(0x0500000C, r); }
        }
        if (!mine) return std::wstring(L"The driver did not give access to this card");

        line(L"5. Reading the chip's name"); u32 zero = 0, boot = 0; uint8_t st = 0; u32 s = read(&zero, 1, &boot, &st);
        line(fmt(L"   status %X (%X), entry %X, value %08X", s, err, st, boot));
        if (s || st) return std::wstring(L"The driver refused to read the chip");
        if (boot >> 20 < 0x1B0 || boot >> 20 > 0x1BF) return std::wstring(L"This is not an RTX 50 chip, so nothing more was read");
        return L"";
    }
};
bool decode(u32 w, double& t) { if (w >> 16 != 0x4000) return false; unsigned c = (w >> 8) & 255; t = (w & 0xFFFF) / 256.0; return c && c != 255 && t <= 130; }
}

bool hotSpotTest(const Gpu& g, const std::wstring& path, const std::wstring& top, int seconds, std::function<Val()> core, std::atomic<bool>& stop, std::wstring& result) {
    // Every step is on the disk before the driver gets it. If Windows goes down, the last line says where.
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (f == INVALID_HANDLE_VALUE) { result = L"The result file could not be written"; return false; }
    auto put = [&](const std::wstring& s) { std::string b = U(s); DWORD n; WriteFile(f, b.data(), (DWORD)b.size(), &n, nullptr); FlushFileBuffers(f); };
    auto line = [&](const std::wstring& s) { put(s + L"\r\n"); };
    struct Close { HANDLE f; ~Close() { CloseHandle(f); } } closer{ f };
    auto fail = [&](const std::wstring& s) { line(L"STOPPED: " + s); result = s; return false; };
    put(L"\xFEFF" + top + L"\r\nRTX 50 hot spot test, read only\r\n");
    Door d; { std::wstring e = d.begin(g.bus, line); if (!e.empty()) return fail(e); }
    line(L"6. Reading the 32 temperature entries once a second"); u32 at[COUNT], v[COUNT]; uint8_t e[COUNT]; double lo[COUNT], hi[COUNT], best = 0; int seen[COUNT] = {}, good = 0;
    for (u32 i = 0; i < COUNT; i++) { at[i] = FIRST + i * 4; lo[i] = 1e9; hi[i] = -1e9; }
    for (int k = 0; k < seconds && !stop; k++) {
        u32 s = d.read(at, COUNT, v, e); if (s) return fail(fmt(L"The driver refused the temperature entries (%X, %X)", s, d.err));
        if (!k) for (u32 i = 0; i < COUNT; i++) line(fmt(L"   %06X = %08X, entry %X", at[i], v[i], e[i]));
        double m = 0; int n = 0; for (u32 i = 0; i < COUNT; i++) { double t; if (e[i] || !decode(v[i], t)) continue; n++; seen[i]++; m = std::max(m, t); lo[i] = std::min(lo[i], t); hi[i] = std::max(hi[i], t); }
        Val c = core(); SYSTEMTIME w; GetLocalTime(&w);
        line(fmt(L"   %02d:%02d:%02d  GPU %s, highest entry %s, %d entries", w.wHour, w.wMinute, w.wSecond, c ? fmt(L"%.1f C", *c).c_str() : L"-", n ? fmt(L"%.2f C", m).c_str() : L"-", n));
        if (n) { good++; best = std::max(best, m); }
        for (int i = 0; i < 10 && !stop && k + 1 < seconds; i++) Sleep(HOT_WAIT / 10);
    }
    line(L"7. Lowest and highest of each entry"); for (u32 i = 0; i < COUNT; i++) if (seen[i]) line(fmt(L"   %06X: %.2f to %.2f C, %d times", at[i], lo[i], hi[i], seen[i]));
    d.shut(); if (!good) return fail(L"The driver answered, but no entry holds a temperature");
    line(L"Finished"); result = fmt(L"It worked. Highest value %.0f °C", best); return true;
}

// ---- the reading for the normal row
static std::wstring markFile() { return exeDir() + L"nwrgputester_hotspot.tmp"; }
static Door* s_door; static int s_state, s_bad, s_goodReads, s_tries; static double s_next; static std::optional<double> s_value; static std::wstring s_why;
static void unmark() { DeleteFileW(markFile().c_str()); }
void hotSpotClose() { bool early = s_door && s_goodReads < 3; delete s_door; s_door = nullptr; s_state = s_bad = s_goodReads = s_tries = 0; s_next = 0; s_value.reset(); s_why.clear(); if (early) unmark(); }
// Asked about once a second. Goes quiet when the driver stops answering and tries again later, five times at most.
std::optional<double> hotSpotRead(const Gpu& g, std::wstring& why) {
    double n = nowSec(); why = s_why; if (s_state == 2 || n < s_next) return s_value; s_next = n + 0.9;
    if (!s_door) {
        // The mark stays behind only if the PC or the program went down during the first readings. Then it is not tried again.
        if (!s_tries && GetFileAttributesW(markFile().c_str()) != INVALID_FILE_ATTRIBUTES) { s_state = 2; why = s_why = L"The RTX 50 hot spot is off, because the PC or the program stopped while reading it the last time. To turn it on again, delete nwrgputester_hotspot.tmp beside the program."; return s_value; }
        HANDLE f = CreateFileW(markFile().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, nullptr); if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, "RTX 50 hot spot is being tried\r\n", 32, &w, nullptr); FlushFileBuffers(f); CloseHandle(f); }
        s_door = new Door; s_goodReads = s_bad = 0; std::wstring e = s_door->begin(g.bus, [](const std::wstring&) {});
        if (!e.empty()) {
            bool admin = s_door->refused; delete s_door; s_door = nullptr; unmark(); s_value.reset();
            if (admin) { s_state = 2; why = s_why = L"To see the hot spot of this card, start the program with \"Run as administrator\"."; } else if (++s_tries >= 5) s_state = 2; else s_next = n + 60;
            return s_value;
        }
    }
    u32 at[COUNT], v[COUNT]; uint8_t e[COUNT]; double m = 0; for (u32 i = 0; i < COUNT; i++) at[i] = FIRST + i * 4;
    if (s_door->read(at, COUNT, v, e) == 0) for (u32 i = 0; i < COUNT; i++) { double t; if (!e[i] && decode(v[i], t)) m = std::max(m, t); }
    if (m > 0) { s_value = m; s_bad = 0; if (++s_goodReads == 3) { unmark(); s_tries = 0; } return s_value; }
    if (++s_bad >= 3) { s_value.reset(); delete s_door; s_door = nullptr; unmark(); if (++s_tries >= 5) s_state = 2; else s_next = n + 60; }
    return s_value;
}
