// Test stand-in for nvml.dll and nvapi64.dll, so the sensor code can run without a card. Never shipped.
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
struct M { const char* key; const char* name; int fans; int mem; int ram; unsigned rails[4]; double share[4]; unsigned long long gb; int gen; double limit; };
static M models[] = {
 { "3090", "NVIDIA GeForce RTX 3090", 3, 9, 15, { 250, 251, 228, 255 }, { .31, .31, .28, .10 }, 24, 4, 390 },
 { "4090", "NVIDIA GeForce RTX 4090", 2, 7, 15, { 12, 241, 234, 255 }, { .94, .25, .75, .06 }, 24, 4, 480 },
 { "LAP", "NVIDIA GeForce RTX 4090 Laptop GPU", 0, 7, 15, { 244, 12, 14, 0 }, { .5, .75, .2, 0 }, 16, 4, 150 },
 { "5090", "NVIDIA GeForce RTX 5090", 2, 2, 17, { 250, 0, 0, 255 }, { .97, 0, 0, .03 }, 32, 5, 575 },
 { "H100", "NVIDIA H100 PCIe", 0, -1, 0, { 0, 0, 0, 0 }, { 0 }, 80, 5, 350 } };
static M& m() { static M* p = nullptr; if (!p) { p = models; char* e = getenv("NWR_FAKE"); if (e) for (auto& x : models) if (!strcmp(x.key, e)) p = &x; } return *p; }
static bool lap() { return m().key[0] == 'L'; }
static bool srv() { return m().fans == 0 && !lap(); }
static double t() { static DWORD t0 = GetTickCount(); return (GetTickCount() - t0) / 1000.0; }
static double heat() { char* e = getenv("NWR_FAKE_HEAT"); if (getenv("NWR_FAKE_FLAT")) return atof(e); return (e ? atof(e) : 37) * (1 - exp(-t() / 15)); }
static double watts() { return 40 + (m().limit - 40) * (1 - exp(-t() / 6)) + 3 * sin(t()); }
#define E extern "C" __declspec(dllexport) int
struct Pci { char l[16]; unsigned dom, bus, dev, id, sub; char b[32]; }; struct Mem { unsigned long long t, f, u; }; struct Ut { unsigned g, m; };
struct Fld { unsigned id, sc; long long a, b; int type, ret; union { double d; unsigned ui; unsigned long long ull; } v; };
E nvmlInit_v2() { return 0; } E nvmlDeviceGetCount_v2(unsigned* n) { *n = 1; return 0; } E nvmlDeviceGetHandleByIndex_v2(unsigned, void** h) { *h = (void*)1; return 0; }
E nvmlDeviceGetName(void*, char* n, unsigned) { strcpy(n, m().name); return 0; } E nvmlDeviceGetPciInfo_v3(void*, Pci* p) { memset(p, 0, sizeof *p); p->bus = 1; return 0; }
E nvmlDeviceGetTemperature(void*, int, unsigned* v) { char* c = getenv("NWR_FAKE_STUCK"); *v = c ? atoi(c) : (unsigned)(35 + heat()); return 0; } E nvmlDeviceGetUtilizationRates(void*, Ut* u) { u->g = 99; u->m = 78; return 0; }
E nvmlDeviceGetClockInfo(void*, int k, unsigned* v) { *v = k == 0 ? 1860 : 9751; return 0; } E nvmlDeviceGetPowerUsage(void*, unsigned* v) { *v = (unsigned)(watts() * 1000); return 0; }
E nvmlDeviceGetEnforcedPowerLimit(void*, unsigned* v) { *v = (unsigned)(m().limit * 1000); return 0; } E nvmlDeviceGetPowerManagementDefaultLimit(void*, unsigned* v) { *v = (unsigned)((getenv("NWR_FAKE_TDP") ? atof(getenv("NWR_FAKE_TDP")) : m().limit) * 1000); return 0; } E nvmlDeviceGetMemoryInfo(void*, Mem* x) { x->t = m().gb << 30; x->u = 1400ull << 20; x->f = x->t - x->u; return 0; }
E nvmlDeviceGetCurrentClocksThrottleReasons(void*, unsigned long long* r) { char* c = getenv("NWR_FAKE_NVML"); *r = c ? atoi(c) : 4; return 0; } E nvmlDeviceGetGpuMaxPcieLinkGeneration(void*, unsigned* v) { *v = m().gen; return 0; } E nvmlDeviceGetMaxPcieLinkWidth(void*, unsigned* v) { *v = 16; return 0; }
E nvmlDeviceGetCurrPcieLinkGeneration(void*, unsigned* v) { *v = m().gen; return 0; } E nvmlDeviceGetCurrPcieLinkWidth(void*, unsigned* v) { *v = 16; return 0; }
E nvmlDeviceGetNumFans(void*, unsigned* v) { *v = m().fans; return 0; } E nvmlDeviceGetFanSpeed_v2(void*, unsigned i, unsigned* v) { *v = 72 - i; return 0; }
E nvmlDeviceGetFieldValues(void*, int n, Fld* f) {
    char* e = getenv("NWR_FAKE_PCIE"); int k = e ? atoi(e) : 0;            // 0 = all quiet, 1 = new errors every 4 s, 2 = not supported
    for (; n > 0; n--, f++) {
        f->ret = 3; if (f->id == 82 && srv()) { f->type = 1; f->ret = 0; f->v.ui = (unsigned)(41 + heat()); continue; }
        bool link = f->id == 94 || f->id == 95 || f->id == 169 || (f->id >= 173 && f->id <= 183); if (!link || k == 2) continue;
        int z = k == 1 ? (int)(t() / 4) : 0; f->ret = 0; f->type = 3; f->v.ull = f->id == 169 ? 1401 + (int)t() : f->id == 176 || f->id == 177 ? z : f->id == 183 && f->sc == 5 ? z * 3 : 0;
    }
    return 0;
}
static int ok() { return 0; } static int en(void** h, unsigned* n) { h[0] = (void*)2; *n = 1; return 0; } static int none(void**, unsigned* n) { *n = 0; return -6; } static int bus(void*, unsigned* b) { *b = 1; return 0; } static int ram(void*, unsigned* b) { *b = m().ram; return 0; }
struct Th { unsigned v, mask; int r[8], t[32]; };
static int therm(void*, Th* x) { if (x->v != (168 | 2 << 16)) return -9; if (x->mask >> 12) return -5; memset(x->t, 0, 128); x->t[0] = (int)((35 + heat()) * 256); x->t[1] = (int)((getenv("NWR_FAKE_HOT") ? atof(getenv("NWR_FAKE_HOT")) : 43 + heat() * 1.1) * 256); if (m().mem >= 0) x->t[m().mem] = (int)((getenv("NWR_FAKE_VRAM") ? atof(getenv("NWR_FAKE_VRAM")) : 48 + heat() * 1.3) * 256); return 0; }
static int systype(void*, int* v) { *v = lap() ? 1 : 2; return 0; }
static int volt(void*, unsigned* v) { if (v[0] != (76 | 1 << 16)) return -9; v[10] = 931000; return 0; }
static int perf(void*, unsigned char* p) { if (*(unsigned*)p != 0x10550) return -9; char* c = getenv("NWR_FAKE_CAP"); if (c && *c == 'f') return -1; *(unsigned*)(p + 16) = c ? atoi(c) : t() > 8 ? 1 : 4; return 0; }
static int fans(void*, unsigned* p) { if (p[0] != (1704 | 1 << 16)) return -9; p[1] = m().fans; for (int i = 0; i < m().fans; i++) { unsigned* q = p + 10 + i * 13; q[0] = i + 1; q[1] = 2180 - i * 45; q[4] = 72 - i; } return 0; }
static int minfo(void*, unsigned char* p) { if (*(unsigned*)p != (3240 | 3 << 16)) return -9; p[4] = 1; unsigned mask = 1; unsigned* c = (unsigned*)(p + 40); c[3] = 6; c[4] = 245; for (int i = 0; i < 4; i++) if (m().rails[i]) { unsigned* d = (unsigned*)(p + 40 + 60 * (i + 1)); d[3] = 6; d[4] = m().rails[i]; mask |= 2u << i; } *(unsigned*)(p + 16) = mask; return 0; }
static int mstat(void*, unsigned char* p) { if (*(unsigned*)p != 0x1059C) return -9; for (int i = 0; i < 5; i++) { double w = watts() * (i ? m().share[i - 1] : 1); unsigned* q = (unsigned*)(p + 28 + 44 * i); q[0] = (unsigned)(w * 1000); q[4] = lap() ? (i == 1 ? 5500000 : i >= 2 ? 20200000 : 0) : 12040000 + i * 11000; q[3] = (unsigned)(w / 12 * 1000); } return 0; }
extern "C" __declspec(dllexport) void* nvapi_QueryInterface(unsigned id) {
    if (srv()) { switch (id) { case 0x0150E828: return (void*)ok; case 0xE5AC921F: return (void*)none; case 0xD9930B07: return (void*)en; case 0x1BE0B8E5: return (void*)bus; case 0x3D358A0C: return (void*)perf; } return nullptr; }
    switch (id) { case 0x0150E828: return (void*)ok; case 0xE5AC921F: return (void*)en; case 0x1BE0B8E5: return (void*)bus; case 0xBAAABFCC: return (void*)systype; case 0x57F7CAAC: return (void*)ram; case 0x65FE3AAD: return (void*)therm; case 0x465F9BCF: return (void*)volt; case 0x3D358A0C: return (void*)perf; case 0x35AED5E8: return (void*)fans; case 0xC12EB19E: return (void*)minfo; case 0xF40238EF: return (void*)mstat; } return nullptr;
}
