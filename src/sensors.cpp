// NWR GPU Tester - finds the cards and reads their sensors.
// NVIDIA: NVML (documented) plus NVAPI (hot spot, memory junction, voltage, connectors).
// AMD: ADL. Any card: PCIe link from Windows, load and memory from Windows counters.
// Anything a card does not report stays empty. Values are never estimated.
#include "common.h"
#include "resource.h"
#include <initguid.h>
#include <devpkey.h>
#include <pciprop.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <dxgi1_4.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <malloc.h>

Sensors g_sensors;

template <class T> static T sym(HMODULE m, const char* n) { return m ? (T)(void*)GetProcAddress(m, n) : nullptr; }
static HMODULE sysLoad(const wchar_t* n) { return LoadLibraryExW(n, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); }

// ------------------------------------------------------------------- NVML
namespace nv {
typedef void* Dev;
struct Pci { char legacy[16]; unsigned domain, bus, device, devId, subId; char busId[32]; };
struct Mem { unsigned long long total, free, used; };
struct Util { unsigned gpu, mem; };
struct FanRpm { unsigned version, fan, speed; };
struct Field { unsigned id, scope; long long ts, lat; int type, ret; union { double d; unsigned ui; unsigned long long ull; int si; } v; };
static_assert(sizeof(Field) == 40, "nvml field");
static HMODULE lib;
#define NVML_FN(name, ...) static int (*name)(__VA_ARGS__);
NVML_FN(Init) NVML_FN(Count, unsigned*) NVML_FN(ByIndex, unsigned, Dev*) NVML_FN(Name, Dev, char*, unsigned)
NVML_FN(PciInfo, Dev, Pci*) NVML_FN(Temp, Dev, int, unsigned*) NVML_FN(UtilRates, Dev, Util*) NVML_FN(Clock, Dev, int, unsigned*)
NVML_FN(Power, Dev, unsigned*) NVML_FN(PowerLimit, Dev, unsigned*) NVML_FN(PowerDefault, Dev, unsigned*) NVML_FN(MemInfo, Dev, Mem*) NVML_FN(Reasons, Dev, unsigned long long*)
NVML_FN(MaxGen, Dev, unsigned*) NVML_FN(GpuMaxGen, Dev, unsigned*) NVML_FN(MaxWidth, Dev, unsigned*) NVML_FN(CurGen, Dev, unsigned*) NVML_FN(CurWidth, Dev, unsigned*)
NVML_FN(NumFans, Dev, unsigned*) NVML_FN(FanPct, Dev, unsigned, unsigned*) NVML_FN(FanRpmGet, Dev, FanRpm*) NVML_FN(Fields, Dev, int, Field*)
static bool load() {
    lib = sysLoad(L"nvml.dll");
    if (!lib) {
        wchar_t p[MAX_PATH];
        if (ExpandEnvironmentStringsW(L"%ProgramW6432%\\NVIDIA Corporation\\NVSMI\\nvml.dll", p, MAX_PATH)) lib = LoadLibraryExW(p, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
#define G(v, n) v = sym<decltype(v)>(lib, "nvml" n);
    G(Init, "Init_v2") G(Count, "DeviceGetCount_v2") G(ByIndex, "DeviceGetHandleByIndex_v2") G(Name, "DeviceGetName") G(PciInfo, "DeviceGetPciInfo_v3")
    G(Temp, "DeviceGetTemperature") G(UtilRates, "DeviceGetUtilizationRates") G(Clock, "DeviceGetClockInfo") G(Power, "DeviceGetPowerUsage")
    G(PowerLimit, "DeviceGetEnforcedPowerLimit") G(PowerDefault, "DeviceGetPowerManagementDefaultLimit") G(MemInfo, "DeviceGetMemoryInfo") G(Reasons, "DeviceGetCurrentClocksThrottleReasons")
    if (!Reasons) { G(Reasons, "DeviceGetCurrentClocksEventReasons") }
    G(MaxGen, "DeviceGetMaxPcieLinkGeneration") G(GpuMaxGen, "DeviceGetGpuMaxPcieLinkGeneration") G(MaxWidth, "DeviceGetMaxPcieLinkWidth")
    G(CurGen, "DeviceGetCurrPcieLinkGeneration") G(CurWidth, "DeviceGetCurrPcieLinkWidth") G(NumFans, "DeviceGetNumFans")
    G(FanPct, "DeviceGetFanSpeed_v2") G(FanRpmGet, "DeviceGetFanSpeedRPM") G(Fields, "DeviceGetFieldValues")
#undef G
    return Init && Count && ByIndex && PciInfo && Init() == 0;
}
static bool field(Dev d, unsigned id, double& out) {
    if (!Fields) return false;
    Field f = {}; f.id = id;
    if (Fields(d, 1, &f) != 0 || f.ret != 0) return false;
    out = f.type == 0 ? f.v.d : f.type == 1 ? f.v.ui : f.type == 4 ? f.v.si : (double)f.v.ull;
    return true;
}
}

// ------------------------------------------------------------------- NVAPI
namespace na {
typedef void* H;
static void* (*query)(unsigned);
template <class T> static T fn(unsigned id) { return query ? (T)query(id) : nullptr; }
#define VER(T, v) (unsigned)(sizeof(T) | ((v) << 16))
struct Thermal { unsigned version, mask; int reserved[8]; int temp[32]; };
struct Volt { unsigned version, flags, zero[8], uv, uvHigh, unknown[7]; };
struct Freq { unsigned version, type; struct { unsigned present, khz; } d[32]; };
struct FanItem { unsigned id, rpm, minLevel, maxLevel, level, reserved[8]; };
struct Fans { unsigned version, count; unsigned long long reserved[4]; FanItem it[32]; };
struct Pstates { unsigned version, flags; struct { unsigned present, percent; } u[8]; };
struct Perf { unsigned version, unk1; unsigned long long timer; unsigned limit, unk2[3]; unsigned long long timers[3]; unsigned unk3[326]; };
struct Channel { unsigned devMask, offset, limit, type, rail, voltFixed, pSlope, cSlope; int cOffset; unsigned char reserved[8]; unsigned data[4]; };
struct Relation { int type; unsigned char channel; unsigned data[8]; };
struct MonInfo { unsigned version; unsigned char supported; unsigned period, samples, channelMask, relMask, totalMask; unsigned char totalIdx, reserved[8]; Channel ch[32]; Relation rel[32]; };
#pragma pack(push, 1)
struct MonEntry { unsigned avg, mn, mx, current, uv; unsigned long long energy; unsigned char reserved[16]; };
#pragma pack(pop)
struct MonStatus { unsigned version, channelMask, total; unsigned char reserved[16]; MonEntry e[32]; };
static_assert(sizeof(Thermal) == 168 && sizeof(Volt) == 76 && sizeof(Freq) == 264, "nvapi");
static_assert(sizeof(Fans) == 1704 && sizeof(Perf) == 1360 && sizeof(Channel) == 60 && sizeof(MonInfo) == 3240 && sizeof(MonStatus) == 1436, "nvapi");
static int (*GetThermal)(H, Thermal*); static int (*GetVolt)(H, Volt*); static int (*GetFreq)(H, Freq*); static int (*GetFans)(H, Fans*);
static int (*GetPstates)(H, Pstates*); static int (*GetPerf)(H, Perf*); static int (*GetMonInfo)(H, MonInfo*); static int (*GetMon)(H, MonStatus*);
static int (*SystemType)(H, int*); static int (*BusId)(H, unsigned*); static int (*RamType)(H, unsigned*); static int (*FullName)(H, char*);
static std::vector<H> handles;
static void load() {
    HMODULE m = sysLoad(L"nvapi64.dll");
    query = sym<void* (*)(unsigned)>(m, "nvapi_QueryInterface");
    auto init = fn<int (*)()>(0x0150E828);
    if (!init || init() != 0) { query = nullptr; return; }
    GetThermal = fn<decltype(GetThermal)>(0x65FE3AAD); GetVolt = fn<decltype(GetVolt)>(0x465F9BCF); GetFreq = fn<decltype(GetFreq)>(0xDCB616C3);
    GetFans = fn<decltype(GetFans)>(0x35AED5E8); GetPstates = fn<decltype(GetPstates)>(0x60DED2ED); GetPerf = fn<decltype(GetPerf)>(0x3D358A0C);
    GetMonInfo = fn<decltype(GetMonInfo)>(0xC12EB19E); GetMon = fn<decltype(GetMon)>(0xF40238EF); BusId = fn<decltype(BusId)>(0x1BE0B8E5);
    SystemType = fn<decltype(SystemType)>(0xBAAABFCC); RamType = fn<decltype(RamType)>(0x57F7CAAC); FullName = fn<decltype(FullName)>(0xCEEE8E9F);
    for (unsigned id : { 0xE5AC921Fu, 0xD9930B07u }) {            // display cards, then compute-only (TCC) cards
        auto en = fn<int (*)(H*, unsigned*)>(id); H h[64] = {}; unsigned n = 0;
        if (en && en(h, &n) == 0) for (unsigned i = 0; i < n && i < 64; i++)
            if (std::find(handles.begin(), handles.end(), h[i]) == handles.end()) handles.push_back(h[i]);
    }
}
// Highest sensor mask the card accepts. Asking for more than it has fails.
static unsigned thermalMask(H h) {
    unsigned best = 0;
    if (GetThermal) for (int i = 0; i < 32; i++) {
        Thermal t = {}; t.version = VER(Thermal, 2); t.mask = 1u << i;
        if (GetThermal(h, &t) != 0) break;
        best |= 1u << i;
    }
    return best;
}
}

// ------------------------------------------------------------------- AMD ADL
namespace adl {
struct Info { int size, index; char udid[256]; int bus, dev, func, vendor; char name[256], display[256]; int present, exist; char path[256], pathExt[256], pnp[256]; int osIndex; };
struct Log { int size; struct { int supported, value; } s[256]; };
static void* ctx;
static int (*QueryLog)(void*, int, Log*); static int (*VramUsed)(void*, int, int*);
static std::vector<Info> cards;
static void* __stdcall alloc(int n) { return malloc(n); }
static void load() {
    HMODULE m = sysLoad(L"atiadlxx.dll"); if (!m) return;
    auto create = sym<int (*)(void* (__stdcall*)(int), int, void**)>(m, "ADL2_Main_Control_Create");
    auto count = sym<int (*)(void*, int*)>(m, "ADL2_Adapter_NumberOfAdapters_Get");
    auto info = sym<int (*)(void*, Info*, int)>(m, "ADL2_Adapter_AdapterInfo_Get");
    QueryLog = sym<decltype(QueryLog)>(m, "ADL2_New_QueryPMLogData_Get"); VramUsed = sym<decltype(VramUsed)>(m, "ADL2_Adapter_DedicatedVRAMUsage_Get");
    int n = 0;
    if (!create || !count || !info || create(alloc, 1, &ctx) != 0 || count(ctx, &n) != 0 || n <= 0) return;
    std::vector<Info> v(n); for (auto& i : v) i.size = sizeof(Info);
    if (info(ctx, v.data(), (int)(sizeof(Info) * n)) != 0) return;
    for (auto& i : v) {
        bool seen = false; for (auto& c : cards) seen |= c.bus == i.bus && c.dev == i.dev;
        if (!seen && i.bus >= 0) cards.push_back(i);
    }
}
}

// ------------------------------------------------------------- Windows generic
struct KmtOpenLuid { LUID luid; UINT h; };
struct KmtQuery { UINT h; int type; void* data; UINT size; };
struct KmtAddress { UINT bus, dev, func; };
struct KmtPerf { UINT index; ULONGLONG memFreq, maxMemFreq, maxMemFreqOc, memBw, pcieBw; ULONG fanRpm, power, temperature; UCHAR overridden; };
static LONG(WINAPI* kmtOpen)(KmtOpenLuid*); static LONG(WINAPI* kmtQuery)(KmtQuery*); static LONG(WINAPI* kmtClose)(UINT*);
static bool kmt(LUID l, int type, void* d, UINT n) {
    KmtOpenLuid o = { l, 0 };
    if (!kmtOpen || !kmtQuery || kmtOpen(&o) != 0) return false;
    KmtQuery q = { o.h, type, d, n }; LONG r = kmtQuery(&q);
    if (kmtClose) kmtClose(&o.h);
    return r == 0;
}

static DWORD prop32(DEVINST d, const DEVPROPKEY& k) {
    DEVPROPTYPE t; DWORD v = 0; ULONG n = sizeof v;
    return CM_Get_DevNode_PropertyW(d, &k, &t, (PBYTE)&v, &n, 0) == CR_SUCCESS && n == 4 ? v : 0;
}
static bool busOf(DEVINST d, int& bus, int& dev) {
    DEVPROPTYPE t; DWORD b = 0, a = 0; ULONG n = 4, n2 = 4;
    if (CM_Get_DevNode_PropertyW(d, &DEVPKEY_Device_BusNumber, &t, (PBYTE)&b, &n, 0) != CR_SUCCESS) return false;
    if (CM_Get_DevNode_PropertyW(d, &DEVPKEY_Device_Address, &t, (PBYTE)&a, &n2, 0) != CR_SUCCESS) return false;
    bus = (int)b; dev = (int)(a >> 16); return true;
}
static bool isAmdBridge(DEVINST d) {
    wchar_t id[MAX_DEVICE_ID_LEN];
    return CM_Get_Device_IDW(d, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS && wcsstr(id, L"PCI\\VEN_1002");
}
static DEVINST findDevNode(const Gpu& g) {
    static const GUID display = { 0x4d36e968, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    HDEVINFO s = SetupDiGetClassDevsW(&display, nullptr, nullptr, DIGCF_PRESENT); DEVINST found = 0;
    if (s == INVALID_HANDLE_VALUE) return 0;
    SP_DEVINFO_DATA d = { sizeof d };
    for (DWORD i = 0; !found && SetupDiEnumDeviceInfo(s, i, &d); i++) {
        int b, v; if (busOf(d.DevInst, b, v) && b == g.bus && v == g.dev) found = d.DevInst;
    }
    if (!found) {                                                     // one card of this maker: no need for the address
        int hits = 0; DEVINST one = 0; wchar_t id[MAX_DEVICE_ID_LEN]; std::wstring key = fmt(L"PCI\\VEN_%04X", g.vendor);
        for (DWORD i = 0; SetupDiEnumDeviceInfo(s, i, &d); i++) if (CM_Get_Device_IDW(d.DevInst, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS && wcsstr(id, key.c_str())) { hits++; one = d.DevInst; }
        if (hits == 1) found = one;
    }
    SetupDiDestroyDeviceInfoList(s); return found;
}
// From the card up to the slot. AMD cards have a switch of their own on the board, so the link in
// the slot is not the chip's link: it is the one of the topmost bridge that AMD made.
static std::vector<DEVINST> slotPath(const Gpu& g, DEVINST* port) {
    std::vector<DEVINST> v; DEVINST p = findDevNode(g), up; if (port) *port = 0; if (!p) return v;
    v.push_back(p); while (v.size() < 6 && CM_Get_Parent(&up, p, 0) == CR_SUCCESS) { if (g.vendor == 0x1002 && isAmdBridge(up)) { v.push_back(up); p = up; } else { if (port) *port = up; break; } }
    return v;
}
static void readLink(Readings& r); static bool fullWidth();

struct Counters {
    PDH_HQUERY q = nullptr; PDH_HCOUNTER load = nullptr, mem = nullptr; bool primed = false; std::wstring luid;
    void open(LUID l) {
        close(); luid = fmt(L"luid_0x%08X_0x%08X", (unsigned)l.HighPart, (unsigned)l.LowPart);
        if (PdhOpenQueryW(nullptr, 0, &q) != ERROR_SUCCESS) { q = nullptr; return; }
        PdhAddEnglishCounterW(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &load);
        PdhAddEnglishCounterW(q, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &mem);
        PdhCollectQueryData(q);
    }
    void close() { if (q) PdhCloseQuery(q); q = nullptr; load = mem = nullptr; }
    void read(Val& loadOut, Val& memOut) {
        if (!q || PdhCollectQueryData(q) != ERROR_SUCCESS) return;
        for (int pass = 0; pass < 2; pass++) {
            PDH_HCOUNTER c = pass ? mem : load; if (!c) continue;
            DWORD n = 0, cnt = 0; std::vector<std::pair<std::wstring, double>> eng;
            if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &n, &cnt, nullptr) != (PDH_STATUS)PDH_MORE_DATA) continue;
            std::vector<char> buf(n); auto* it = (PDH_FMT_COUNTERVALUE_ITEM_W*)buf.data();
            if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &n, &cnt, it) != ERROR_SUCCESS) continue;
            for (DWORD i = 0; i < cnt; i++) {
                std::wstring name = it[i].szName; if (it[i].FmtValue.CStatus > 1 || name.find(luid) == std::wstring::npos) continue;
                if (pass) { memOut = memOut.value_or(0) + it[i].FmtValue.doubleValue; continue; }
                size_t p = name.find(L"_eng_"); std::wstring key = p == std::wstring::npos ? name : name.substr(p);
                bool hit = false; for (auto& e : eng) if (e.first == key) { e.second += it[i].FmtValue.doubleValue; hit = true; }
                if (!hit) eng.push_back({ key, it[i].FmtValue.doubleValue });
            }
            for (auto& e : eng) loadOut = std::min(100.0, std::max(loadOut.value_or(0), e.second));
        }
    }
};

static Counters counters;

// --------------------------------------------------------------- card listing
static bool isServerName(const std::wstring& n) {
    for (auto* k : { L"Tesla", L"A100", L"A800", L"H100", L"H200", L"H800", L"B100", L"B200", L"B300", L"GH200", L"L40", L"L4", L"L20", L"L2", L"A40", L"A30", L"A16", L"A10", L"A2", L"V100", L"P100", L"P40", L"P4", L"T4",
                     L"Instinct", L"MI50", L"MI60", L"MI100", L"MI210", L"MI250", L"MI300", L"MI325", L"MI350", L"Data Center GPU" }) {
        size_t p = n.find(k), e = p + wcslen(k);
        if (p != std::wstring::npos && (p == 0 || n[p - 1] == L' ') && (e == n.size() || !iswalnum(n[e]) || k[0] == L'M' || n[e] == L'G' || n[e] == L'S')) return true;
    }
    return false;
}

void Sensors::init() {
    HMODULE gdi = sysLoad(L"gdi32.dll");
    kmtOpen = sym<decltype(kmtOpen)>(gdi, "D3DKMTOpenAdapterFromLuid"); kmtQuery = sym<decltype(kmtQuery)>(gdi, "D3DKMTQueryAdapterInfo"); kmtClose = sym<decltype(kmtClose)>(gdi, "D3DKMTCloseAdapter");
    bool haveNvml = nv::load(); na::load(); adl::load();

    IDXGIFactory1* f = nullptr;
    if (!testOption(L"NWR_TEST_NO_GRAPHICS") && SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f))) {
        IDXGIAdapter1* a;
        for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++) {
            DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d); a->Release();
            if (((d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || d.VendorId == 0x1414) && !softwareTestMode()) continue;
            Gpu g; g.name = d.Description; g.vendor = d.VendorId; g.hasDxgi = true; g.luid = d.AdapterLuid; g.vram = d.DedicatedVideoMemory; if (testOption(L"NWR_TEST_AMD")) { g.vendor = 0x1002; g.name = L"Radeon RX 7900 XTX"; }
            KmtAddress ad = {};
            if (kmt(g.luid, 6, &ad, sizeof ad)) { g.bus = (int)ad.bus; g.dev = (int)ad.dev; }
            gpus.push_back(g);
        }
        f->Release();
    }
    unsigned n = 0;
    if (haveNvml && nv::Count(&n) == 0) for (unsigned i = 0; i < n; i++) {
        nv::Dev h; nv::Pci p = {}; if (nv::ByIndex(i, &h) != 0 || nv::PciInfo(h, &p) != 0) continue;
        Gpu* g = nullptr;
        for (auto& x : gpus) if (x.vendor == 0x10DE && x.bus == (int)p.bus && x.dev == (int)p.device && !x.nvml) { g = &x; break; }
        if (!g) for (auto& x : gpus) if (x.vendor == 0x10DE && x.bus < 0 && !x.nvml) { g = &x; break; }
        if (!g) { gpus.push_back({}); g = &gpus.back(); g->vendor = 0x10DE; }
        char nm[96] = {}; if (nv::Name && nv::Name(h, nm, 96) == 0) g->name = W(nm);
        g->nvml = h; g->domain = (int)p.domain; g->bus = (int)p.bus; g->dev = (int)p.device;
        nv::Mem m; if (nv::MemInfo && nv::MemInfo(h, &m) == 0) g->vram = m.total;
    }
    for (auto h : na::handles) { unsigned b = 0; if (na::BusId && na::BusId(h, &b) == 0) for (auto& g : gpus) if (g.vendor == 0x10DE && g.bus == (int)b && !g.nvapi) { g.nvapi = h; break; } }
    for (auto& c : adl::cards) for (auto& g : gpus) if (g.vendor == 0x1002 && (g.bus == c.bus || (g.bus < 0 && softwareTestMode())) && g.adl < 0) { g.adl = c.index; break; }

    if (clLoad()) for (auto& c : clDevices()) {
        if (c.cpu && !softwareTestMode()) continue;
        Gpu* g = nullptr;
        for (auto& x : gpus) if (!x.clDevice && c.luidOk && x.hasDxgi && !memcmp(&x.luid, &c.luid, sizeof(LUID))) g = &x;
        if (!g && c.bus >= 0) for (auto& x : gpus) if (!x.clDevice && x.bus == c.bus && x.dev == c.dev && (!x.domain || x.domain == c.domain)) g = &x;
        if (!g && c.bus < 0) for (auto& x : gpus) if (!g && !x.clDevice && (x.vendor == c.vendor || softwareTestMode())) g = &x;
        if (!g) {
            bool dup = false; for (auto& x : gpus) dup |= x.clDevice && c.bus >= 0 && x.bus == c.bus && x.dev == c.dev;
            if (dup) continue;
            gpus.push_back({}); g = &gpus.back(); g->name = c.name; g->vendor = c.vendor; g->bus = c.bus; g->dev = c.dev < 0 ? 0 : c.dev; g->vram = c.mem;
        }
        g->clPlatform = c.platform; g->clDevice = c.device; g->integrated = c.unified; if (!g->vram) g->vram = c.mem;
    }
    for (auto& g : gpus) {
        for (auto* p : { L"NVIDIA ", L"AMD ", L"Intel(R) " }) if (g.name.rfind(p, 0) == 0) g.name = g.name.substr(wcslen(p));
        g.server = isServerName(g.name) || (!g.hasDxgi && g.clDevice);
    }
    std::stable_sort(gpus.begin(), gpus.end(), [](const Gpu& a, const Gpu& b) { return a.integrated < b.integrated; });
}

// -------------------------------------------------------------------- polling
static std::wstring capText(unsigned nvapiLimit, bool haveNvapi, unsigned long long r, bool haveNvml) {
    std::vector<std::pair<const wchar_t*, const wchar_t*>> v;
    if (haveNvapi) {
        if (nvapiLimit & 1) v.push_back({ L"PWR", L"at the power limit" });
        if (nvapiLimit & 2) v.push_back({ L"Thrm", L"at the temperature limit" });
        if (nvapiLimit & 4) v.push_back({ L"VRel", L"at the voltage limit" });
        if (nvapiLimit & 8) v.push_back({ L"VOp", L"at the highest voltage allowed" });
        if (nvapiLimit & 16) v.push_back({ L"Idle", L"nothing to do" });
        if (v.empty() && nvapiLimit) return fmt(L"Other, code %X", nvapiLimit);
    }
    // NVML has no voltage reasons. When it has to stand in, the text says "basic".
    bool basic = false;
    if (haveNvml && v.empty()) {
        basic = true;
        if (r & (4 | 0x80)) v.push_back({ L"PWR", L"at the power limit" });
        if (r & (0x20 | 0x40)) v.push_back({ L"Thrm", L"at the temperature limit" });
        if ((r & 8) && !(r & (0x40 | 0x80))) v.push_back({ L"HW", L"slowed down by the card" });
        if (r & 0x10) v.push_back({ L"Sync", L"matched to another card" });
        if (r & 0x102) v.push_back({ L"Set", L"clock limit set in software" });
        if (r & 1) v.push_back({ L"Idle", L"nothing to do" });
    }
    if (v.empty()) return haveNvapi ? L"None, running freely" : haveNvml ? L"Voltage limit not reported" : L"";
    if (basic) { std::wstring s; for (auto& p : v) s += (s.empty() ? L"" : L" + ") + std::wstring(p.first); return s + L" (basic reading)"; }
    if (v.size() == 1) return std::wstring(v[0].first) + L", " + v[0].second;
    std::wstring s; for (auto& p : v) s += (s.empty() ? L"" : L" + ") + std::wstring(p.first);
    return s;
}

static int extIndex(unsigned rail) {            // order of the 12 V connectors
    switch (rail) { case 250: return 0; case 251: return 1; case 228: return 2; case 229: return 3; case 230: return 4; case 231: return 5; case 252: return 10; case 253: return 11; }
    return -1;
}

static double s_rated = -1; static bool s_laptop; static int s_seen; static double s_sum[32]; static bool s_rtx50; static std::vector<LinkCount> s_link; static int s_differs, s_same; static std::vector<int> s_plug, s_guess; static unsigned s_thermMask; static na::MonInfo s_mon; static bool s_monOk; static unsigned s_ram; static std::vector<DEVINST> s_path; static DEVINST s_port;

static void openGpu(const Gpu& g) {
    s_rated = -1; hotSpotClose(); s_rtx50 = g.vendor == 0x10DE && (g.name.find(L"RTX 50") != std::wstring::npos || g.name.find(L"Blackwell") != std::wstring::npos);
    s_laptop = g.name.find(L"Laptop") != std::wstring::npos || g.name.find(L"Max-Q") != std::wstring::npos || g.name.find(L"Mobile") != std::wstring::npos; s_seen = 0; memset(s_sum, 0, sizeof s_sum);
    s_link.clear(); s_differs = s_same = 0; s_plug.clear(); s_guess.clear(); s_thermMask = 0; s_monOk = false; s_ram = 0; counters.close();
    if (g.nvapi) {
        s_thermMask = na::thermalMask(g.nvapi);
        memset(&s_mon, 0, sizeof s_mon); s_mon.version = VER(na::MonInfo, 3);
        s_monOk = na::GetMonInfo && na::GetMon && na::GetMonInfo(g.nvapi, &s_mon) == 0 && s_mon.channelMask;
        if (na::RamType) na::RamType(g.nvapi, &s_ram);
        int kind = 0; if (na::SystemType && na::SystemType(g.nvapi, &kind) == 0 && kind == 1) s_laptop = true;
    }
    s_path = slotPath(g, &s_port);
    if (g.hasDxgi && !g.nvml) counters.open(g.luid);
}

// Newer cards name their power plug with a rail number that no public list explains. The plug is
// still easy to tell: it is a 12 V input, and together with the slot it makes up the board's total.
// The channel (or two, for two plugs) must fit in four readings in a row before it is shown.
static bool knownRail(unsigned q) { return (q >= 1 && q <= 9) || q == 11 || q == 222 || q == 223 || (q >= 226 && q <= 231) || (q >= 236 && q <= 255); }
// A laptop has no plug and no 12 V. The same channel carries its battery or charger voltage.
// Everything the chip uses comes through it, so it is the largest one at that voltage.
static int findInput(const na::MonStatus& s) {
    int best = -1; s_seen++;
    for (int i = 0; i < 32; i++) if (((s_mon.channelMask >> i) & 1) && s_mon.ch[i].type && !knownRail(s_mon.ch[i].rail)) {
        double v = s.e[i].uv / 1e6; if (v > 8 && v < 30) s_sum[i] += s.e[i].avg / 1000.0;
        auto measured = [](int k) { return s_mon.ch[k].type == 6 || s_mon.ch[k].type == 8; };
        if (s_sum[i] > 0 && (best < 0 || (measured(i) != measured(best) ? measured(i) : s_sum[i] > s_sum[best]))) best = i;
    }
    return s_seen >= 3 ? best : -1;
}
static void findPlug(const na::MonStatus& s, double slotW, double totalW) {
    for (int i = 0; i < 32; i++) if (((s_mon.channelMask >> i) & 1) && (s_mon.ch[i].rail == 245 || s_mon.ch[i].rail == 223) && s.e[i].avg) { totalW = s.e[i].avg / 1000.0; break; }
    if (totalW < 15) return;
    auto off = [&](const std::vector<int>& p) { double w = slotW - totalW; for (int i : p) w += s.e[i].avg / 1000.0; return fabs(w); };
    if (!s_plug.empty()) { if (off(s_plug) < std::max(8.0, totalW * 0.2)) s_same = 0; else if (++s_same >= 6) { s_plug.clear(); s_guess.clear(); s_same = 0; } return; }
    std::vector<int> c, best; double lead = 1e9;
    for (int i = 0; i < 32; i++) if ((s_mon.channelMask >> i) & 1) {
        unsigned q = s_mon.ch[i].rail; double v = s.e[i].uv / 1e6;
        bool known = knownRail(q);
        if (!known && v > 10.5 && v < 13.8 && s.e[i].avg > 1000) c.push_back(i);
    }
    auto offer = [&](std::vector<int> p, double extra) { double d = off(p), k = d + extra; for (int i : p) if (s_mon.ch[i].type != 6 && s_mon.ch[i].type != 8) k += 0.5; if (d < std::max(2.5, totalW * 0.04) && k < lead) { lead = k; best = p; } };
    for (size_t a = 0; a < c.size(); a++) { offer({ c[a] }, 0); for (size_t b = a + 1; b < c.size(); b++) if (s_mon.ch[c[a]].rail != s_mon.ch[c[b]].rail) offer({ c[a], c[b] }, 3); }
    if (best.empty() || best != s_guess) { s_guess = best; s_same = 0; }
    if (!best.empty() && ++s_same >= 4) { s_plug = best; s_same = 0; }
}

static void readNvidia(const Gpu& g, Readings& r, int connType) {
    unsigned u, w; double d;
    if (g.nvml) {
        if (nv::Temp && nv::Temp(g.nvml, 0, &u) == 0) r.core = u;
        if (nv::field(g.nvml, 82, d) && d > 0) r.vram = d;
        nv::Util t; if (nv::UtilRates && nv::UtilRates(g.nvml, &t) == 0) { r.gpuLoad = t.gpu; r.mcLoad = t.mem; }
        if (nv::Clock && nv::Clock(g.nvml, 0, &u) == 0) r.coreClock = u;
        if (nv::Clock && nv::Clock(g.nvml, 2, &u) == 0) {
            // Show the real chip clock, the way GPU-Z does. The driver reports a multiple of it.
            double div = s_ram == 8 ? 2 : s_ram == 10 || s_ram == 14 ? 4 : s_ram == 15 || (s_ram > 15 && g.name.find(L"RTX 50") != std::wstring::npos) ? 8 : 1;
            r.memClock = u / div;
        }
        if (nv::field(g.nvml, 186, d) && d > 0) r.totalWatts = d / 1000; else if (nv::Power && nv::Power(g.nvml, &u) == 0) r.totalWatts = u / 1000.0;
        if (nv::PowerLimit && nv::PowerLimit(g.nvml, &u) == 0) r.limitWatts = u / 1000.0;
        // TDP is the limit the card came with, so a raised limit shows more than 100 %. A laptop shares its power with the processor and moves the limit, so there the limit of the moment counts.
        if (s_rated < 0) s_rated = nv::PowerDefault && nv::PowerDefault(g.nvml, &u) == 0 ? u / 1000.0 : 0;      // asked once, it never changes
        if (!s_laptop && s_rated > 0) r.tdpWatts = s_rated; else if (r.limitWatts && *r.limitWatts > 0) r.tdpWatts = r.limitWatts;
        if (r.totalWatts && r.tdpWatts) r.tdp = *r.totalWatts * 100 / *r.tdpWatts;
        nv::Mem m; if (nv::MemInfo && nv::MemInfo(g.nvml, &m) == 0) { r.memUsed = (double)m.used; r.memTotal = (double)m.total; }
        if ((nv::GpuMaxGen && nv::GpuMaxGen(g.nvml, &u) == 0) || (nv::MaxGen && nv::MaxGen(g.nvml, &u) == 0)) r.genMax = u;
        if (nv::MaxWidth && nv::MaxWidth(g.nvml, &u) == 0) r.lanesMax = u;
        if (nv::CurGen && nv::CurGen(g.nvml, &u) == 0) r.gen = u;
        if (nv::CurWidth && nv::CurWidth(g.nvml, &u) == 0) r.lanes = u;
        if (nv::NumFans && nv::NumFans(g.nvml, &u) == 0) {
            r.fansKnown = true;
            for (unsigned i = 0; i < u; i++) {
                FanRow f; f.name = fmt(L"Fan %u", i + 1);
                if (nv::FanPct && nv::FanPct(g.nvml, i, &w) == 0) f.percent = w;
                nv::FanRpm q = { 0x100000C, i, 0 }; if (nv::FanRpmGet && nv::FanRpmGet(g.nvml, &q) == 0) f.rpm = q.speed;
                r.fans.push_back(f);
            }
        }
    }
    unsigned limit = 0; bool haveLimit = false; unsigned long long reasons = 0; bool haveReasons = g.nvml && nv::Reasons && nv::Reasons(g.nvml, &reasons) == 0;
    if (g.nvapi) {
        if (na::GetPerf) { na::Perf p = {}; p.version = VER(na::Perf, 1); if (na::GetPerf(g.nvapi, &p) == 0) { limit = p.limit; haveLimit = true; } }
        if (s_thermMask) {
            na::Thermal t = {}; t.version = VER(na::Thermal, 2); t.mask = s_thermMask;
            if (na::GetThermal(g.nvapi, &t) == 0) {
                auto T = [&](int i) -> Val { double v = t.temp[i] / 256.0; return ((s_thermMask >> i) & 1) && v > 0 && v < 150 ? Val(v) : Val(); };
                bool g50 = g.name.find(L"RTX 50") != std::wstring::npos || g.name.find(L"Blackwell") != std::wstring::npos;
                bool g40 = g.name.find(L"RTX 40") != std::wstring::npos || g.name.find(L"Ada Generation") != std::wstring::npos;
                // Some drivers (576.02 is known for it) return the same old GPU temperature for ever, through
                // NVML and the public call alike. The chip's own sensor keeps working, so it comes first.
                Val chip = T(0), hs = g50 ? Val() : T(1);
                if (chip && (!hs || (*chip <= *hs + 3 && *chip >= *hs - 45))) {
                    if (r.core && fabs(*r.core - *chip) > 4) { if (++s_differs >= 5) r.driverCore = *r.core; } else s_differs = 0;
                    r.core = chip;
                }
                if (!g50) r.hot = T(1);                       // RTX 50 hides it here, see hotspot.cpp
                if (!r.vram) {
                    if (g50) r.vram = T(2); else if (g40) r.vram = T(7);
                    else { r.vram = T(9); Val o = T(8); if (o && (!r.vram || *o > *r.vram)) r.vram = o; }
                }
            }
        }
        if (na::GetVolt) { na::Volt v = {}; v.version = VER(na::Volt, 1); if (na::GetVolt(g.nvapi, &v) == 0 && v.uv) r.coreVolt = v.uv / 1e6; }
        if (na::GetFans && (!r.fansKnown || std::any_of(r.fans.begin(), r.fans.end(), [](FanRow& f) { return !f.rpm || !f.percent; }))) {
            na::Fans f = {}; f.version = VER(na::Fans, 1);
            if (na::GetFans(g.nvapi, &f) == 0 && f.count <= 32) {
                r.fansKnown = true;
                for (unsigned i = 0; i < f.count; i++) {
                    if (i >= r.fans.size()) r.fans.push_back({ fmt(L"Fan %u", i + 1), {}, {} });
                    r.fans[i].rpm = f.it[i].rpm; if (!r.fans[i].percent) r.fans[i].percent = f.it[i].level;
                }
            }
        }
        if (!g.nvml && na::GetPstates) {
            na::Pstates p = {}; p.version = VER(na::Pstates, 1);
            if (na::GetPstates(g.nvapi, &p) == 0) { if (p.u[0].present & 1) r.gpuLoad = p.u[0].percent; if (p.u[1].present & 1) r.mcLoad = p.u[1].percent; }
        }
        na::MonStatus s = {}; s.version = VER(na::MonStatus, 1); s.channelMask = s_mon.channelMask;
        if (s_monOk && na::GetMon(g.nvapi, &s) == 0) {
            struct Row { int order; unsigned rail; bool sensor; double v, w; }; std::vector<Row> ext; std::optional<Row> slot;
            for (int i = 0; i < 32; i++) if ((s_mon.channelMask >> i) & 1) {
                auto& c = s_mon.ch[i]; if (c.type == 0) continue;
                Row q = { extIndex(c.rail), c.rail, c.type == 6 || c.type == 8, s.e[i].uv / 1e6, s.e[i].avg / 1000.0 };
                if (q.w > 2000 || q.v > 60) continue;         // not a believable 12 V reading
                if (c.rail == 255 || c.rail == 222) { if (!slot || (q.sensor && !slot->sensor)) slot = q; }
                else if (q.order >= 0) {
                    auto it = std::find_if(ext.begin(), ext.end(), [&](Row& x) { return x.rail == q.rail; });
                    if (it == ext.end()) ext.push_back(q); else if (q.sensor && !it->sensor) *it = q;
                }
            }
            if (ext.empty() && s_laptop) { int i = findInput(s); if (i >= 0) ext.push_back({ 0, s_mon.ch[i].rail, true, s.e[i].uv / 1e6, s.e[i].avg / 1000.0 }); }
            else if (ext.empty() && slot) { findPlug(s, slot->w, r.totalWatts.value_or(s.total / 1000.0)); for (int i : s_plug) ext.push_back({ 0, s_mon.ch[i].rail, true, s.e[i].uv / 1e6, s.e[i].avg / 1000.0 }); }
            std::sort(ext.begin(), ext.end(), [](const Row& a, const Row& b) { return a.order < b.order; });
            // The driver does not say which plug is fitted. More than an 8-pin can
            // carry means 12VHPWR; a low limit leaves it open, so the name stays neutral.
            double each = ext.empty() || !r.limitWatts ? 0 : (*r.limitWatts - 75) / (double)ext.size();
            for (size_t i = 0; i < ext.size(); i++) {
                std::wstring kind = s_laptop ? L"Laptop input" : ext[i].order >= 10 ? L"6-pin" : connType == CONN_8PIN ? L"8-pin" : connType == CONN_16PIN || each > 200 ? L"12VHPWR" : ext.size() >= 3 ? L"8-pin" : L"Connector";
                PowerRow p; p.name = kind + (ext.size() > 1 || kind == L"Connector" ? fmt(L" #%d", (int)i + 1) : L"");
                if (ext[i].v > 0) p.volts = ext[i].v; p.watts = ext[i].w; r.power.push_back(p);
            }
            if (!ext.empty()) for (size_t i = ext.size(); i < 3; i++) { PowerRow p; p.name = fmt(L"Connector %d", (int)i + 1); p.used = false; r.power.push_back(p); }
            else for (int i = 0; i < 3; i++) r.power.push_back({ fmt(L"Connector %d", i + 1), {}, {} });
            PowerRow p; p.name = L"PCIe slot 12 V"; if (slot) { if (slot->v > 0) p.volts = slot->v; p.watts = slot->w; }
            r.power.push_back(p);
        }
    }
    r.laptop = s_laptop;
    r.perfCap = capText(limit, haveLimit, reasons, haveReasons);
}

static void readLink(Readings& r) {
    if (s_path.empty()) return;
    auto take = [](int& to, DWORD v, DWORD top) { if (!to && v > 0 && v <= top) to = (int)v; };
    DEVINST slot = s_path.back();
    take(r.gen, prop32(slot, DEVPKEY_PciDevice_CurrentLinkSpeed), 7); take(r.lanes, prop32(slot, DEVPKEY_PciDevice_CurrentLinkWidth), 32);
    take(r.genMax, prop32(slot, DEVPKEY_PciDevice_MaxLinkSpeed), 7); take(r.lanesMax, prop32(slot, DEVPKEY_PciDevice_MaxLinkWidth), 32);
    // The port on the mainboard is the other end of the same link, so its present speed is the same.
    if (s_port) { take(r.gen, prop32(s_port, DEVPKEY_PciDevice_CurrentLinkSpeed), 7); take(r.lanes, prop32(s_port, DEVPKEY_PciDevice_CurrentLinkWidth), 32); }
    // The chip has the same generation as its board's switch. Its width can differ, see fullWidth.
    take(r.genMax, prop32(s_path[0], DEVPKEY_PciDevice_MaxLinkSpeed), 7);
    if (fullWidth()) take(r.lanesMax, prop32(s_path[0], DEVPKEY_PciDevice_MaxLinkWidth), 32);
}
static int genOf(int v) {
    switch (v) { case 25: return 1; case 50: return 2; case 80: return 3; case 160: return 4; case 320: return 5; }   // tenths of GT/s
    return v >= 0 && v <= 4 ? v + 1 : 0;
}
// Cards whose slot link is as wide as the chip's own. Smaller AMD cards have 8 or 4 lanes in the
// slot while the chip itself says 16, so for those the width stays out.
static bool fullWidth() {
    wchar_t id[MAX_DEVICE_ID_LEN] = {}; if (CM_Get_Device_IDW(s_path[0], id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return false;
    const wchar_t* q = wcsstr(id, L"VEN_1002&DEV_"); unsigned d = q ? wcstoul(q + 13, nullptr, 16) : 0;
    return (d >= 0x73A0 && d <= 0x73DF) || (d >= 0x7440 && d <= 0x747F) || (d >= 0x7550 && d <= 0x755F);   // Navi 21, 22, 31, 32, 48
}
static void readAmd(const Gpu& g, Readings& r) {
    r.noRails = true;
    adl::Log l = {}; l.size = sizeof l;
    if (!adl::QueryLog || adl::QueryLog(adl::ctx, g.adl, &l) != 0) return;
    auto S = [&](int i, double k = 1) -> Val { return l.s[i].supported ? Val(l.s[i].value * k) : Val(); };
    r.coreClock = S(1); r.memClock = S(2); r.core = S(8); r.vram = S(9); r.hot = S(27); r.gpuLoad = S(19); r.mcLoad = S(20); r.coreVolt = S(21, 0.001);
    r.totalWatts = S(73); if (!r.totalWatts) { r.totalWatts = S(23); r.totalIsChipOnly = (bool)r.totalWatts; }
    if (l.s[14].supported || l.s[15].supported) { r.fansKnown = true; r.fans.push_back({ L"All fans", S(15), S(14) }); }
    // Windows knows the slot's link on some PCs only. Otherwise the driver's sensors 40 and 41 give it:
    // the speed counts from zero (3 = Gen 4) and the lanes are a plain number. On a 7900 XTX they read
    // 3 and 4 while GPU-Z showed x4 4.0. A speed above what the card can do is not shown.
    readLink(r);
    if (!r.gen && l.s[40].supported) { int v = genOf(l.s[40].value); if (v && (!r.genMax || v <= r.genMax)) r.gen = v; }
    if (!r.lanes && l.s[41].supported) for (int w : { 1, 2, 4, 8, 12, 16 }) if (l.s[41].value == w) r.lanes = w;
    // Share of time each limit held the card back. AMD has used two orders for these sensors; the
    // older one goes on past 58. A 7900 XTX at rest gives 13 for
    // temperature at 37 °C, so a small share is no limit, and heat has to show in the temperatures.
    bool old = false, any = false; for (int i = 59; i <= 70; i++) old |= l.s[i].supported != 0; for (int i = 52; i <= 57; i++) any |= l.s[i].supported != 0;
    if (any || old) {
        auto top = [&](int a, int b) { int m = 0; for (int i = a; i <= b; i++) if (l.s[i].supported && l.s[i].value <= 100) m = std::max(m, l.s[i].value); return m; };
        int therm = old ? top(52, 63) : top(52, 54), pwr = old ? top(67, 70) : top(55, 55), cur = old ? top(64, 66) : top(56, 56), volt = old ? 0 : top(57, 57); if (r.core.value_or(0) < 90 && r.hot.value_or(0) < 100 && r.vram.value_or(0) < 100) therm = 0;
        int most = std::max(std::max(therm, pwr), std::max(cur, volt));
        r.perfCap = most < 25 ? (r.gpuLoad.value_or(100) < 5 ? L"Idle, nothing to do" : L"None, running freely") : most == pwr ? L"PWR, at the power limit" : most == therm ? L"Thrm, at the temperature limit" : most == cur ? L"Current, at the current limit" : L"VOp, at the highest voltage allowed";
    }
    int mb = 0; if (adl::VramUsed && adl::VramUsed(adl::ctx, g.adl, &mb) == 0) { r.memUsed = mb * 1048576.0; r.memTotal = (double)g.vram; }
}

// The PCIe counters, in the order HWiNFO lists them. NVIDIA's driver has all of them. AMD's has none.
static const struct { const wchar_t* name; unsigned id; bool error; } LINK[] = {
    { L"Receiver errors", 175, true }, { L"Replays", 94, true }, { L"Replay rollovers", 95, true }, { L"Bad DLLPs", 178, true }, { L"Bad TLPs", 176, true }, { L"LCRC errors", 182, true },
    { L"NAKs sent", 177, true }, { L"NAKs received", 174, true }, { L"Recoveries", 169, false }, { L"Correctable errors", 173, true }, { L"Non-fatal errors", 179, true }, { L"Fatal errors", 180, true }, { L"Unsupported requests", 181, true } };
static void readLinkErrors(const Gpu& g, Readings& r) {
    const int N = sizeof LINK / sizeof *LINK, LANES = 16; nv::Field f[N + LANES] = {};
    for (int i = 0; i < N; i++) f[i].id = LINK[i].id; for (int i = 0; i < LANES; i++) { f[N + i].id = 183; f[N + i].scope = i; }
    bool ok = g.nvml && nv::Fields && nv::Fields(g.nvml, N + LANES, f) == 0; int lanes = r.lanesMax > 0 && r.lanesMax < LANES ? r.lanesMax : LANES;
    if ((int)s_link.size() != N + lanes) { s_link.clear(); for (auto& q : LINK) { LinkCount c; c.name = q.name; c.error = q.error; s_link.push_back(c); } for (int i = 0; i < lanes; i++) { LinkCount c; c.name = fmt(L"Lane %d errors", i); s_link.push_back(c); } }
    for (int i = 0; i < N + lanes; i++) {
        auto& c = s_link[i]; c.now.reset(); if (!ok || f[i].ret != 0) continue;
        unsigned long long v = f[i].type == 0 ? (unsigned long long)f[i].v.d : f[i].type == 1 ? f[i].v.ui : f[i].type == 4 ? (unsigned long long)std::max(0, f[i].v.si) : f[i].v.ull;
        c.now = v; if (!c.lo || v < *c.lo) c.lo = v; if (!c.hi || v > *c.hi) c.hi = v;
    }
    r.linkErrors = s_link;
}
std::optional<unsigned long long> linkTotal(const std::vector<LinkCount>& v) { std::optional<unsigned long long> t; for (auto& c : v) if (c.error && c.now) t = t.value_or(0) + *c.now; return t; }

void Sensors::poll() {
    int i = sel; Readings r;
    if (i >= 0 && i < (int)gpus.size()) {
        const Gpu& g = gpus[i];
        if (i != curGpu) { openGpu(g); curGpu = i; }
        if (g.nvml || g.nvapi) { readNvidia(g, r, connectorType); if (s_rtx50 && !r.hot) r.hot = hotSpotRead(g, r.hotNote); }
        else if (g.adl >= 0) readAmd(g, r);
        if (g.hasDxgi) {
            KmtPerf p = {};
            if (!g.nvml && kmt(g.luid, 62, &p, sizeof p)) {
                if (!r.core && p.temperature > 0 && p.temperature < 1500) r.core = p.temperature / 10.0;
                if (!r.fansKnown && p.fanRpm > 0) { r.fansKnown = true; r.fans.push_back({ L"All fans", {}, Val(p.fanRpm) }); }
            }
            Val load, mem; counters.read(load, mem);
            if (!r.gpuLoad) r.gpuLoad = load;
            if (!r.memUsed && mem) { r.memUsed = mem; r.memTotal = (double)g.vram; }
        }
        if (!(r.genMax && r.gen && r.lanes && r.lanesMax)) readLink(r);
    }
    if (r.power.empty()) { for (int k = 1; k <= 3; k++) r.power.push_back({ fmt(L"Connector %d", k), {}, {} }); r.power.push_back({ L"PCIe slot 12 V", {}, {} }); }
    if (i >= 0 && i < (int)gpus.size()) readLinkErrors(gpus[i], r);
    r.when = nowSec();
    std::lock_guard<std::mutex> l(mx); cur = r;
}
Readings Sensors::get() { std::lock_guard<std::mutex> l(mx); return cur; }
void Sensors::start() {
    poll();
    th = std::thread([this] { while (!quit) { for (int i = 0; i < 5 && !quit; i++) Sleep(100); if (!quit) poll(); } });
}
void Sensors::stop() { quit = true; if (th.joinable()) th.join(); hotSpotClose(); counters.close(); }

std::wstring driverVersion() {
    char b[96] = {}; auto f = sym<int (*)(char*, unsigned)>(nv::lib, "nvmlSystemGetDriverVersion"); return f && f(b, 95) == 0 ? std::wstring(b, b + strlen(b)) : L"";
}
static std::wstring linkReport(const Gpu& g) {
    DEVINST port; auto v = slotPath(g, &port); std::wstring s = v.empty() ? L"PCIe: Windows device not found\r\n" : L"PCIe path, from the card to the mainboard (now speed/width, most speed/width):\r\n"; if (port) v.push_back(port);
    for (DEVINST d : v) {
        wchar_t id[MAX_DEVICE_ID_LEN] = {}; CM_Get_Device_IDW(d, id, MAX_DEVICE_ID_LEN, 0); int b = -1, k = -1; busOf(d, b, k); std::wstring q = id; size_t cut = q.find(L"&SUBSYS"); if (cut != std::wstring::npos) q.resize(cut);   // no serial numbers
        s += fmt(L"  %s, bus %d:", q.c_str(), b); const DEVPROPKEY* keys[] = { &DEVPKEY_PciDevice_CurrentLinkSpeed, &DEVPKEY_PciDevice_CurrentLinkWidth, &DEVPKEY_PciDevice_MaxLinkSpeed, &DEVPKEY_PciDevice_MaxLinkWidth };
        for (auto* key : keys) { DEVPROPTYPE t = 0; DWORD x = 0; ULONG n = sizeof x; CONFIGRET c = CM_Get_DevNode_PropertyW(d, key, &t, (PBYTE)&x, &n, 0); s += c == CR_SUCCESS ? fmt(L" %u", x) : fmt(L" error %u", (unsigned)c); }
        s += L"\r\n";
    }
    return s;
}
std::wstring Sensors::rawReport(int i) {
    std::wstring s = L"NWR GPU Tester " NWR_VERSION L" sensor report\r\n\r\n";
    for (auto& g : gpus) s += fmt(L"Card: %s, vendor %04X, bus %d, %.1f GiB, graphics %d, OpenCL %d, NVML %d, NVAPI %d, ADL %d, server %d\r\n", g.name.c_str(), g.vendor, g.bus, g.vram / 1073741824.0, g.hasDxgi, g.clDevice != nullptr, g.nvml != nullptr, g.nvapi != nullptr, g.adl, g.server);
    if (i < 0 || i >= (int)gpus.size()) return s;
    Gpu& g = gpus[i]; s += L"\r\nSelected: " + g.name + L"\r\n" + linkReport(g);
    if (g.nvapi) {
        int kind = 0, ks = na::SystemType ? na::SystemType(g.nvapi, &kind) : -999; s += fmt(L"System type status %d, %d\r\n", ks, kind);
        unsigned mask = na::thermalMask(g.nvapi); na::Thermal t = {}; t.version = VER(na::Thermal, 2); t.mask = mask;
        s += fmt(L"Thermal mask %08X, status %d\r\n", mask, mask ? na::GetThermal(g.nvapi, &t) : -1);
        for (int k = 0; k < 32; k++) if ((mask >> k) & 1) s += fmt(L"  temp[%d] = %.2f\r\n", k, t.temp[k] / 256.0);
        na::Volt v = {}; v.version = VER(na::Volt, 1); int st = na::GetVolt ? na::GetVolt(g.nvapi, &v) : -999; s += fmt(L"Voltage status %d, %u uV\r\n", st, v.uv);
        na::Perf p = {}; p.version = VER(na::Perf, 1); st = na::GetPerf ? na::GetPerf(g.nvapi, &p) : -999; s += fmt(L"PerfCap status %d, bits %08X\r\n", st, p.limit);
        na::Fans f = {}; f.version = VER(na::Fans, 1); st = na::GetFans ? na::GetFans(g.nvapi, &f) : -999; s += fmt(L"Fans status %d, count %u\r\n", st, f.count);
        for (unsigned k = 0; k < f.count && k < 32; k++) s += fmt(L"  fan id %u: %u RPM, %u %%\r\n", f.it[k].id, f.it[k].rpm, f.it[k].level);
        static na::MonInfo m; memset(&m, 0, sizeof m); m.version = VER(na::MonInfo, 3); st = na::GetMonInfo ? na::GetMonInfo(g.nvapi, &m) : -999;
        s += fmt(L"Power monitor info status %d, channels %08X\r\n", st, m.channelMask);
        na::MonStatus q = {}; q.version = VER(na::MonStatus, 1); q.channelMask = m.channelMask; int s2 = st == 0 && na::GetMon ? na::GetMon(g.nvapi, &q) : -999;
        s += fmt(L"Power monitor status %d, total %u mW\r\n", s2, q.total);
        for (int k = 0; k < 32; k++) if ((m.channelMask >> k) & 1) s += fmt(L"  channel %d: type %u, rail %u, %u mW, %u uV, %u mA\r\n", k, m.ch[k].type, m.ch[k].rail, q.e[k].avg, q.e[k].uv, q.e[k].current);
        unsigned ram = 0; if (na::RamType) na::RamType(g.nvapi, &ram); s += fmt(L"Memory type code %u\r\n", ram);
    }
    if (g.nvapi && na::query) {
        struct { unsigned version, count; struct { int controller; int minT, maxT, now, target; } s[3]; } t = {}; t.version = VER(decltype(t), 2);
        auto f = na::fn<int (*)(na::H, unsigned, void*)>(0xE3640A56); int st = f ? f(g.nvapi, 15, &t) : -999; s += fmt(L"Public temperature call status %d, count %u", st, t.count); for (unsigned k = 0; k < t.count && k < 3; k++) s += fmt(L", target %d = %d C", t.s[k].target, t.s[k].now); s += L"\r\n";
    }
    if (g.nvml) {
        { Readings q; readLinkErrors(g, q); s += L"PCIe counters:"; for (auto& c : q.linkErrors) s += L" " + c.name + (c.now ? fmt(L" %llu;", *c.now) : L" -;"); s += L"\r\n"; }
        s += L"Driver " + driverVersion() + L"\r\n"; unsigned tc = 0; int ts = nv::Temp ? nv::Temp(g.nvml, 0, &tc) : -1; struct { unsigned version; int sensor, temp; } tv = { 0x100000C, 0, 0 }; auto fv = sym<int (*)(nv::Dev, void*)>(nv::lib, "nvmlDeviceGetTemperatureV"); int vs = fv ? fv(g.nvml, &tv) : -1;
        s += fmt(L"NVML temperature %u (%d), newer call %d (%d)\r\n", tc, ts, tv.temp, vs);
        unsigned a = 0, b = 0; double d; int s1 = nv::Clock ? nv::Clock(g.nvml, 0, &a) : -1, s2 = nv::Clock ? nv::Clock(g.nvml, 2, &b) : -1;
        s += fmt(L"NVML clocks: core %u (%d), memory %u (%d)\r\n", a, s1, b, s2);
        s += nv::field(g.nvml, 82, d) ? fmt(L"NVML memory temperature %.0f\r\n", d) : L"NVML memory temperature not supported\r\n";
        s += nv::field(g.nvml, 186, d) ? fmt(L"NVML instant power %.0f mW\r\n", d) : L"NVML instant power not supported\r\n";
    }
    if (g.adl >= 0 && adl::QueryLog) {
        adl::Log l = {}; l.size = sizeof l; s += fmt(L"ADL status %d\r\n", adl::QueryLog(adl::ctx, g.adl, &l));
        for (int k = 0; k < 256; k++) if (l.s[k].supported) s += fmt(L"  sensor %d = %d\r\n", k, l.s[k].value);
    }
    return s;
}
