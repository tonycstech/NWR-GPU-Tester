// Runs src/hotspot.cpp against a pretend driver that checks every packet. Never shipped.
#include "../src/common.h"
static HANDLE fakeOpen(); static BOOL fakeIo(HANDLE, DWORD, void*, DWORD, void*, DWORD, DWORD*, void*);
#define HOT_OPEN fakeOpen
#define HOT_IO fakeIo
#define HOT_WAIT 10
#include <algorithm>
#include "../src/hotspot.cpp"
#include <cstdio>
#include <cstdarg>
std::wstring fmt(const wchar_t* f, ...) { wchar_t b[2000]; va_list a; va_start(a, f); _vsnwprintf(b, 1999, f, a); va_end(a); b[1999] = 0; return b; }
std::string U(const std::wstring& s) { std::string r(s.size() * 3 + 1, 0); r.resize(WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], (int)r.size(), nullptr, nullptr)); return r; }
static double clock_ = 0; double nowSec() { return clock_ += 1; } std::wstring exeDir() { return L""; }
static int mode, writes, bad, clients, devs; static u32 curDev;
static HANDLE fakeOpen() { if (mode == 1) { SetLastError(5); return INVALID_HANDLE_VALUE; } return CreateEventW(nullptr, 0, 0, nullptr); }
#define CHECK(x) do { if (!(x)) { bad++; printf("bad packet: %s\n", #x); } } while (0)
static BOOL fakeIo(HANDLE, DWORD code, void* in, DWORD n, void* out, DWORD m, DWORD* got, void*) {
    if (code == 0x08DE0004) { u32* o = (u32*)out; CHECK(n == 136 && m == 136); if (((u32*)in)[0] == 1) { o[1] = 2; o[2] = 0x0500; o[3] = 0x0100; } *got = 136; return TRUE; }
    CHECK(code == 0x08DE0008); unsigned char* b = (unsigned char*)in; u32 f[3]; memcpy(f, b, 12); CHECK(f[0] == 0x0100 && !f[1] && f[2] == n - 12);
    Head h; memcpy(&h, b + 12, 48); CHECK(h.sig == 0x4E564441 && h.version == 0x10002 && h.size == n - 12 && h.client == 0x4E562A2A); unsigned char* p = b + 60; h.r1[2] = mode == 2 ? (u32)-10 : 1; memcpy(b + 12, &h, 48); *got = n;
    if (h.id == 0x05000003) { Alloc21 a; memcpy(&a, p, 32); CHECK(n == 92 && a.cls == 0x41); *(u32*)(uintptr_t)a.params = 0xC1D00001; clients++; memcpy(p, &a, 32); }
    else if (h.id == 0x0500002A) { AllocIn a; memcpy(&a, p, 24); CHECK(a.root == 0xC1D00001 && n == 84 + a.size); if (a.cls == 0x80) { CHECK(a.size == 56 && a.parent == a.root); memcpy(&curDev, p + 24, 4); devs++; } else CHECK(a.cls == 0x2080 && a.size == 4 && a.parent == DEV); }
    else if (h.id == 0x0500000C) { Free r; memcpy(&r, p, 16); CHECK(n == 76); if (r.object == r.root) clients--, devs = 0; else { CHECK(r.object == DEV); devs--; } }
    else if (h.id == 0x05000024) {
        Control c; memcpy(&c, p, 32); CHECK(n == 92 && c.object == SUB && c.client == 0xC1D00001);
        if (c.cmd == 0x20800142) { CHECK(c.size == 4); *(u32*)(uintptr_t)c.params = curDev ? 0x0100 : 0x0500; }
        else if (c.cmd == 0x20800122) {
            CHECK(c.size == 48 && curDev == 1); RegOps* r = (RegOps*)(uintptr_t)c.params; RegOp* o = (RegOp*)(uintptr_t)r->ops; if (mode == 3) c.status = 0x1B;
            else for (u32 i = 0; i < r->count; i++) { if (o[i].op) writes++; CHECK(!o[i].type && (!o[i].offset || (o[i].offset >= 0xAD0A80 && o[i].offset <= 0xAD0AFC))); o[i].lo = !o[i].offset ? (mode == 4 ? 0x192000A1 : 0x1B3000A1) : o[i].offset >= 0xAD0A90 && o[i].offset < 0xAD0AA8 ? 0x40003C80 + (o[i].offset & 31) * 64 : o[i].offset & 4 ? 0xBADF5040 : 0; }
        } else CHECK(!"control");
        memcpy(p, &c, 32);
    } else CHECK(!"packet");
    return TRUE;
}
int main() {
    for (mode = 0; mode < 5; mode++) {
        Gpu g; g.bus = 1; std::wstring r; std::atomic<bool> stop{ false }; bool ok = hotSpotTest(g, L"hot.txt", L"top", 3, [] { return Val(49); }, stop, r);
        printf("mode %d: ok %d, %ls | wrong packets %d, writes %d, left open %d %d\n", mode, ok, r.c_str(), bad, writes, clients, devs); if (!mode) CopyFileW(L"hot.txt", L"hot0.txt", FALSE);
    }
    // the normal row: works, goes quiet when the driver refuses, comes back, respects the mark
    Gpu g; g.bus = 1; std::wstring why; auto show = [&](const char* t) { auto v = hotSpotRead(g, why); printf("%s: %s %.2f | %ls | mark %d, wrong %d, writes %d\n", t, v ? "value" : "none", v.value_or(0), why.c_str(), GetFileAttributesW(L"nwrgputester_hotspot.tmp") != INVALID_FILE_ATTRIBUTES, bad, writes); };
    bad = clients = 0; mode = 0; show("first"); show("second"); show("third"); mode = 3; for (int i = 0; i < 4; i++) show("refused"); clock_ += 70; mode = 0; show("back"); hotSpotClose(); show("other card"); hotSpotClose();
    mode = 1; show("no admin"); hotSpotClose(); mode = 3; for (int i = 0; i < 8; i++) { show("never"); clock_ += 70; } hotSpotClose();
    mode = 0; fclose(fopen("nwrgputester_hotspot.tmp", "w")); show("mark left"); printf("sessions open %d\n", clients); DeleteFileW(L"nwrgputester_hotspot.tmp");
}
