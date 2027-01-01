// NWR GPU Tester - windows, settings, log and result image.
#include "common.h"
#include <richedit.h>
#include <shlwapi.h>
#include "resource.h"
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
using std::max; using std::min;
#include <gdiplus.h>

// ------------------------------------------------------------------- helpers
std::wstring W(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); size_t z = w.find(L'\0'); return z == std::wstring::npos ? w : w.substr(0, z); }
std::string U(const std::wstring& s) { int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr); std::string w(n, 0); WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n, nullptr, nullptr); return w; }
std::wstring fmt(const wchar_t* f, ...) { wchar_t b[2048]; va_list a; va_start(a, f); _vsnwprintf(b, 2047, f, a); b[2047] = 0; va_end(a); return b; }
std::wstring exeDir() { wchar_t p[MAX_PATH * 2]; GetModuleFileNameW(nullptr, p, MAX_PATH * 2); std::wstring s = p; return s.substr(0, s.find_last_of(L"\\/") + 1); }
double nowSec() { static LARGE_INTEGER f; LARGE_INTEGER t; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart / (double)f.QuadPart; }
bool softwareTestMode() { static int v = -1; if (v < 0) { wchar_t b[8]; v = GetEnvironmentVariableW(L"NWR_TEST_SOFTWARE", b, 8) > 0; } return v; }

bool testOption(const wchar_t* n) { wchar_t b[8]; return softwareTestMode() && GetEnvironmentVariableW(n, b, 8) > 0; }

enum : COLORREF {
    C_BG = RGB(0x12, 0x11, 0x10), C_BAR = RGB(0x1d, 0x1b, 0x19), C_PANEL = RGB(0x2b, 0x28, 0x25), C_LINE = RGB(0x35, 0x31, 0x2d), C_EDGE = RGB(0x6b, 0x64, 0x5c), C_EDGE2 = RGB(0x7a, 0x71, 0x68), C_HOVER = RGB(0x4a, 0x45, 0x3f),
    C_TEXT = RGB(0xf1, 0xee, 0xe9), C_MUTED = RGB(0xb3, 0xac, 0xa3), C_GOLD = RGB(0xff, 0xb1, 0x3d), C_INK = RGB(0x1b, 0x14, 0x08), C_RED = RGB(0xff, 0x7a, 0x5c),
    G_RED = RGB(0xe8, 0x4a, 0x4a), G_GREEN = RGB(0x3f, 0xb9, 0x50), G_BLUE = RGB(0x4a, 0x9e, 0xff), G_YELLOW = RGB(0xf2, 0xcc, 0x2e)
};
enum { F12, F13, F13B, F14, F14M, F14B, F15B, FC20, FC30, F22B, FCOUNT };
enum {
    ID_GPU = 1000, ID_BURN, ID_MEM, ID_SIZE, ID_CW, ID_CH, ID_TOGGLE, ID_PRESET, ID_SAVEAS, ID_DEFAULT, ID_CORE, ID_HOT, ID_VRAM, ID_MIN, ID_EXPORT, ID_LOGSW, ID_LOG, ID_LOGO, ID_TUBE, ID_SITE,
    M_LOADCFG = 2000, M_FOLDER, M_LOG, M_LOGFILE, M_EXIT, M_COPY, M_RESETLIM, M_DELPRESET, M_SETTINGS, M_FULL, M_HEAT, M_SNAP, M_TOP, M_GRAPHS, M_RESETWIN, M_PCIE, M_HELP, M_CAPHELP, M_CARDHELP, M_REPORT, M_HOTTEST, M_ABOUT, M_METHOD = 2100, M_HAIR = 2150
};
struct Size3 { int w, h; const wchar_t* extra; };
static const Size3 SIZES[] = { { 320, 240, L", lightest" }, { 480, 320, L"" }, { 640, 480, L"" }, { 768, 576, L"" }, { 800, 600, L"" }, { 1024, 768, L"" }, { 1280, 720, L"" }, { 1280, 1024, L"" }, { 1600, 900, L"" }, { 1920, 1080, L"" }, { 2560, 1080, L"" }, { 2560, 1440, L"" }, { 3440, 1440, L"" }, { 3840, 2160, L" (4K)" }, { 5120, 2880, L" (5K)" }, { 7680, 4320, L" (8K), heaviest" } };
static const int NSIZES = sizeof SIZES / sizeof *SIZES;
static const wchar_t* CUSTOM = L"Custom settings";

struct Preset { std::wstring name; int w = 1920, h = 1080, minutes = 10, core = 84, hot = 100, vram = 100, hair = 3; };
static const wchar_t* HAIR[4] = { L"Less", L"Normal", L"More", L"Most" };
struct Config {
    std::vector<Preset> presets; std::wstring def = L"Long 4K run"; int gpu = 0, method = LOAD_SCENE; bool show3d = true, heatFx = true, snap = true, top = false, graphs = true; int x = INT_MIN, y = INT_MIN, sx = INT_MIN, sy = INT_MIN;
    bool log = false; std::wstring logFile = L"nwrgputester.log"; int interval = 1, connector = CONN_AUTO;
};
static Config cfg; static int curPreset = 0; static bool cfgWritable = true;
struct Test { bool g = false, m = false, used = false; double g0 = 0, m0 = 0, gT = 0, mT = 0; uint64_t gBase = 0, gErr = 0, sErr = 0, px = 0, mErr = 0, passes = 0; std::wstring gpu, stop, when, load; bool gRan = false, mRan = false, failed = false; Readings last; Val maxT[3], maxW, maxClk; double sumW = 0; int nW = 0; int w = 0, h = 0; Preset lim; };
static Test test;
static HINSTANCE inst; static HWND wnd, scn; static HFONT fonts[FCOUNT]; static double sc = 1; static Readings rd; static int menuOpen = -1; static bool filling = false, fullScreen = false;
static std::vector<float> hist[3]; static double histStep = 0.5, histNext = 0; static std::wstring logErr; static HBRUSH brBg, brField;
static int X(double v) { return (int)lround(v * sc); }
static HWND ctl(int id) { return GetDlgItem(wnd, id); }
static Preset& P() { return cfg.presets[curPreset]; }
static const Gpu* gpu() { return cfg.gpu >= 0 && cfg.gpu < (int)g_sensors.gpus.size() ? &g_sensors.gpus[cfg.gpu] : nullptr; }

// -------------------------------------------------------------------- config
static std::wstring iniPath() { return exeDir() + L"nwrgputester.ini"; }
static bool readFile(const std::wstring& p, std::string& s) { FILE* f = _wfopen(p.c_str(), L"rb"); if (!f) return false; char b[4096]; size_t n; while ((n = fread(b, 1, 4096, f)) > 0) s.append(b, n); fclose(f); return true; }
static bool loadConfig(const std::wstring& path) {
    std::string text; if (!readFile(path, text)) return false;
    Config c; std::wstring sec; bool newMethod = false; Preset* p = nullptr; std::wstring all = W(text); size_t i = 0;
    if (!all.empty() && all[0] == 0xFEFF) i = 1;
    auto trim = [](std::wstring s) { size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n"); return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1); };
    while (i < all.size()) {
        size_t e = all.find(L'\n', i); if (e == std::wstring::npos) e = all.size(); std::wstring l = trim(all.substr(i, e - i)); i = e + 1;
        if (l.empty() || l[0] == L';' || l[0] == L'#') continue;
        if (l[0] == L'[') { sec = l.substr(1, l.find(L']') - 1); p = nullptr; if (sec.rfind(L"Preset:", 0) == 0 && sec.size() > 7) { c.presets.push_back({}); p = &c.presets.back(); p->name = sec.substr(7); } continue; }
        size_t q = l.find(L'='); if (q == std::wstring::npos) continue; std::wstring k = trim(l.substr(0, q)), v = trim(l.substr(q + 1)); int n = _wtoi(v.c_str());
        auto is = [&](const wchar_t* a) { return !_wcsicmp(k.c_str(), a); }; auto lim = [&](int hi) { return max(0, min(hi, n)); };
        if (p) { if (is(L"Size3D")) { int w = 0, h = 0; if (swscanf(v.c_str(), L"%dx%d", &w, &h) == 2 && w >= 16 && h >= 16 && w <= 16384 && h <= 16384) { p->w = w; p->h = h; } } else if (is(L"StopAfterMinutes")) p->minutes = lim(100000); else if (is(L"MaxGpuCore")) p->core = lim(150); else if (is(L"MaxHotSpot")) p->hot = lim(150); else if (is(L"MaxGpuMemory")) p->vram = lim(150); else if (is(L"HairAmount")) { for (int k = 0; k < 4; k++) if (!_wcsicmp(v.c_str(), HAIR[k])) p->hair = k; } }
        else if (is(L"DefaultPreset")) c.def = v; else if (is(L"SelectedGpu")) c.gpu = max(0, n); else if (is(L"StressMethod")) { for (int m = 0; m < LOAD_COUNT; m++) if (!_wcsicmp(v.c_str(), LOAD_NAMES[m])) c.method = m; } else if (is(L"MethodSetting")) newMethod = n >= 3; else if (is(L"Show3D")) c.show3d = n; else if (is(L"HeatEffects")) c.heatFx = n; else if (is(L"SnapWindows")) c.snap = n; else if (is(L"AlwaysOnTop")) c.top = n; else if (is(L"TemperatureGraphs")) c.graphs = n;
        else if (is(L"MainX")) c.x = n; else if (is(L"MainY")) c.y = n; else if (is(L"Scene3DX")) c.sx = n; else if (is(L"Scene3DY")) c.sy = n;
        else if (is(L"LogToFile")) c.log = n; else if (is(L"LogFile") && !v.empty()) { c.logFile = v; size_t e = v.size(); if (e > 4 && !_wcsicmp(v.c_str() + e - 4, L".csv")) c.logFile = v == L"nwrgputester_log.csv" ? L"nwrgputester.log" : v.substr(0, e - 4) + L".log"; } else if (is(L"IntervalSeconds")) c.interval = max(1, min(3600, n)); else if (is(L"PowerConnectors")) c.connector = !_wcsicmp(v.c_str(), L"8-pin") ? CONN_8PIN : !_wcsicmp(v.c_str(), L"16-pin") ? CONN_16PIN : CONN_AUTO;
    }
    // Older files only hold what was the default then, so they get the new defaults once: the 3D scene and the most hair.
    if (!newMethod) { if (c.method == LOAD_HASH || c.method == LOAD_AUTO) c.method = LOAD_SCENE; for (auto& q : c.presets) if (q.hair == 1) q.hair = 3; }
    if (c.presets.empty()) return false;
    cfg = c; return true;
}
static int findPreset(const std::wstring& n) { for (size_t i = 0; i < cfg.presets.size(); i++) if (!_wcsicmp(cfg.presets[i].name.c_str(), n.c_str())) return (int)i; return -1; }
static void fixConfig() {
    if (cfg.presets.empty()) cfg.presets = { { L"Quick check", 1920, 1080, 10, 84, 100, 100 }, { L"Long 4K run", 3840, 2160, 60, 84, 100, 100 }, { L"Server 8K run", 7680, 4320, 0, 82, 0, 95 } };
    int d = findPreset(cfg.def); if (d < 0) { d = 0; cfg.def = cfg.presets[0].name; }
    if (findPreset(CUSTOM) < 0) { Preset p = cfg.presets[d]; p.name = CUSTOM; cfg.presets.push_back(p); }
    curPreset = findPreset(cfg.def);
}
static void saveConfig() {
    std::wstring s = L"; NWR GPU Tester settings. Kept in the same folder as the program.\r\n; Every change made in the program is saved here.\r\n\r\n[General]\r\n";
    s += L"DefaultPreset=" + cfg.def + L"\r\nLastPreset=" + P().name + fmt(L"\r\nSelectedGpu=%d\r\nStressMethod=%s\r\nMethodSetting=3\r\nPowerConnectors=%s\r\n\r\n[Windows]\r\nShow3D=%d\r\nHeatEffects=%d\r\nSnapWindows=%d\r\nAlwaysOnTop=%d\r\nTemperatureGraphs=%d\r\n", cfg.gpu, LOAD_NAMES[cfg.method], cfg.connector == CONN_8PIN ? L"8-pin" : cfg.connector == CONN_16PIN ? L"16-pin" : L"auto", cfg.show3d, cfg.heatFx, cfg.snap, cfg.top, cfg.graphs);
    if (cfg.x != INT_MIN) s += fmt(L"MainX=%d\r\nMainY=%d\r\n", cfg.x, cfg.y);
    if (cfg.sx != INT_MIN) s += fmt(L"Scene3DX=%d\r\nScene3DY=%d\r\n", cfg.sx, cfg.sy);
    s += fmt(L"\r\n[Logging]\r\nLogToFile=%d\r\nLogFile=", cfg.log) + cfg.logFile + fmt(L"\r\nIntervalSeconds=%d\r\n\r\n; One section per preset. Size3D is width x height in pixels.\r\n; Temperatures are in C. 0 turns a limit off.\r\n", cfg.interval);
    for (auto& p : cfg.presets) s += L"[Preset:" + p.name + fmt(L"]\r\nSize3D=%dx%d\r\nStopAfterMinutes=%d\r\nMaxGpuCore=%d\r\nMaxHotSpot=%d\r\nMaxGpuMemory=%d\r\nHairAmount=%s\r\n\r\n", p.w, p.h, p.minutes, p.core, p.hot, p.vram, HAIR[p.hair]);
    std::string u = U(s); std::wstring tmp = iniPath() + L".tmp"; FILE* f = _wfopen(tmp.c_str(), L"wb"); bool ok = false;
    if (f) { ok = fwrite(u.data(), 1, u.size(), f) == u.size(); ok = fclose(f) == 0 && ok; ok = ok && MoveFileExW(tmp.c_str(), iniPath().c_str(), MOVEFILE_REPLACE_EXISTING); }
    if (ok != cfgWritable && wnd) InvalidateRect(wnd, nullptr, FALSE);
    cfgWritable = ok;
}

// ------------------------------------------------------------------- drawing
static void loadFonts() { for (int i = 0; i < 4; i++) { HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_FONT + i), RT_RCDATA); DWORD n = 0; AddFontMemResourceEx(LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r), nullptr, &n); } }
static HFONT mkFont(double px, const wchar_t* face, int weight, double s) { return CreateFontW(-max(8, (int)lround(px * s)), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, CLEARTYPE_QUALITY, 0, face); }
static void makeFonts(HFONT* f, double s) {
    const wchar_t *R = L"Barlow", *M = L"Barlow Medium", *B = L"Barlow SemiBold", *CO = L"Barlow Condensed SemiBold";
    struct { int id; double px; const wchar_t* face; int w; } d[] = { { F12, 12, M, 400 }, { F13, 13, R, 400 }, { F13B, 13, B, 400 }, { F14, 14, R, 400 }, { F14M, 14, M, 400 }, { F14B, 14, B, 400 }, { F15B, 15, B, 400 }, { FC20, 20, CO, 400 }, { FC30, 30, CO, 400 }, { F22B, 22, B, 400 } };
    for (auto& e : d) { if (f[e.id]) DeleteObject(f[e.id]); f[e.id] = mkFont(e.px, e.face, e.w, s); }
}
static void fill(HDC dc, RECT r, COLORREF c) { SetBkColor(dc, c); ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, nullptr, 0, nullptr); }
static void frame(HDC dc, RECT r, COLORREF line, COLORREF bg) { fill(dc, r, line); InflateRect(&r, -max(1, X(1)), -max(1, X(1))); fill(dc, r, bg); }
struct Pen2 {                                           // draws in design pixels
    HDC dc; HFONT* f; double s, ox = 0, oy = 0;
    int px(double v) const { return (int)lround(v * s); }
    RECT rc(double x, double y, double w, double h) const { return { px(ox + x), px(oy + y), px(ox + x + w), px(oy + y + h) }; }
    int text(const std::wstring& t, int font, COLORREF c, double x, double y, double w, double h, UINT fl = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS) const {
        SelectObject(dc, f[font]); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c); RECT r = rc(x, y, w, h); return DrawTextW(dc, t.c_str(), (int)t.size(), &r, fl | DT_NOPREFIX);
    }
    double width(const std::wstring& t, int font) const { SelectObject(dc, f[font]); SIZE z; GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &z); return z.cx / s; }
    void line(double x, double y, double w, COLORREF c) const { RECT r = rc(x, y, w, 1); if (r.bottom <= r.top) r.bottom = r.top + 1; fill(dc, r, c); }
};
static std::wstring num(double v) { std::wstring s = fmt(L"%.0f", v); for (int i = (int)s.size() - 3; i > (s[0] == L'-' ? 1 : 0); i -= 3) s.insert(i, L","); return s; }
static const wchar_t* NR = L"Not reported";
static std::wstring val(const Val& v, const wchar_t* unit, int dec = 0) { return v ? (dec ? fmt(L"%.*f", dec, *v) : num(*v)) + unit : NR; }
static std::optional<unsigned long long> linkSeen; static double linkNext = 0;
static std::wstring link(int g, int l) { return g && !l ? fmt(L"Gen %d", g) : g && l ? fmt(L"Gen %d x%d", g, l) : NR; }
static const wchar_t* TNAME[3] = { L"GPU core", L"Hot spot", L"GPU memory" };
static Val tempOf(const Readings& r, int i) { return i == 0 ? r.core : i == 1 ? r.hot : r.vram; }
static std::vector<std::pair<std::wstring, std::wstring>> loadRows(const Readings& r) {
    std::wstring mem = r.memUsed && r.memTotal ? fmt(L"%.1f of %.0f GiB", *r.memUsed / 1073741824, *r.memTotal / 1073741824) : NR;
    return { { L"GPU load", val(r.gpuLoad, L" %") }, { L"Memory controller load", val(r.mcLoad, L" %") }, { L"Memory in use", mem }, { L"Core clock", val(r.coreClock, L" MHz") }, { L"Memory clock", val(r.memClock, L" MHz") }, { L"Core voltage", val(r.coreVolt, L" V", 3) } };
}
// Connector 1 to 3 are the 6-pin and 8-pin plugs, 12VHPWR has rows of its own.
struct Plug { std::wstring name; Val volts, watts; bool used; };
static std::vector<Plug> plugs(const Readings& r) {
    std::vector<Plug> c, h; bool known = false; size_t n = r.power.empty() ? 0 : r.power.size() - 1;
    for (size_t i = 0; i < n; i++) { auto& q = r.power[i]; if (!q.used) { known = true; continue; } if (q.volts || q.watts) known = true; else continue; (r.laptop || q.name.rfind(L"12VHPWR", 0) == 0 ? h : c).push_back({ L"", q.volts, q.watts, true }); }
    while (c.size() < 3) c.push_back({ L"", {}, {}, !known }); if (h.empty()) h.push_back({ L"", {}, {}, !known });
    for (size_t i = 0; i < c.size(); i++) c[i].name = fmt(L"Connector %d", (int)i + 1); for (size_t i = 0; i < h.size(); i++) h[i].name = std::wstring(r.laptop ? L"Laptop input" : L"12VHPWR") + (h.size() > 1 ? fmt(L" %d", (int)i + 1) : L""); c.insert(c.end(), h.begin(), h.end()); return c;
}
struct Row { std::wstring name, value, extra; int graph = -1; bool hot = false, gap = false, open = false; };
struct Group { COLORREF color; std::vector<Row> rows; };
static Row pcieRow(const Readings& r) { auto t = linkTotal(r.linkErrors); Row q{ L"PCIe errors", t ? num((double)*t) : NR }; q.hot = t && *t; q.open = true; return q; }
static std::vector<Group> groups(const Readings& r, const Preset& lim) {
    std::wstring mem = r.memUsed && r.memTotal ? fmt(L"%.1f of %.0f GiB", *r.memUsed / 1073741824, *r.memTotal / 1073741824) : NR; const wchar_t* C = L" °C"; auto over = [](const Val& v, int l) { return l && v && *v >= l; };
    std::vector<Group> g = {
        { G_RED, { { L"GPU clock", val(r.coreClock, L" MHz") }, { L"GPU temp", val(r.core, C), L"", 0, over(r.core, lim.core) }, { L"Hot spot temp", val(r.hot, C), L"", 1, over(r.hot, lim.hot) }, { L"GPU load", val(r.gpuLoad, L" %") } } },
        { G_GREEN, { { L"Mem clock", val(r.memClock, L" MHz") }, { L"Mem temp", val(r.vram, C), L"", 2, over(r.vram, lim.vram) }, { L"Mem used", mem }, { L"Mem controller load", val(r.mcLoad, L" %") } } } };
    Group f{ G_BLUE, {} }; for (auto& q : r.fans) f.rows.push_back({ q.name, val(q.rpm, L" RPM"), val(q.percent, L" %") }); if (f.rows.empty()) f.rows.push_back({ L"Fans", NR }); g.push_back(f);
    Val sv, sw; if (!r.power.empty()) { sv = r.power.back().volts; sw = r.power.back().watts; }
    Group w{ G_RED, { { L"TDP", val(r.tdp, L" %", 1) }, { r.totalIsChipOnly ? L"GPU chip power" : L"Board power", val(r.totalWatts, L" W") }, { L"PCIe slot power", val(sw, L" W") } } }, v{ G_YELLOW, { { L"PCIe slot voltage", val(sv, L" V", 2) } } }; bool first = true;
    if (r.noRails) { w.rows.pop_back(); w.rows.push_back({ L"Slot and connectors", NR }); g.push_back(w); }
    else { for (auto& q : plugs(r)) { Row a{ q.name + L" power", q.used ? val(q.watts, L" W") : NR }; a.gap = first; first = false; w.rows.push_back(a); v.rows.push_back({ q.name + L" voltage", q.used ? val(q.volts, L" V", 2) : NR }); }
    g.push_back(w); g.push_back(v); }
    g.push_back({ C_EDGE, { { L"GPU core voltage", val(r.coreVolt, L" V", 3) }, { L"PCIe link supported", link(r.genMax, r.lanesMax) }, { L"PCIe link now", link(r.gen, r.lanes) }, pcieRow(r), { L"PerfCap", r.perfCap.empty() ? NR : r.perfCap } } }); return g;
}
static const double ROW = 21, GPAD = 5, GGAP = 7, RW = 300;
static double readingsHeight(const Readings& r) { double h = 0; for (auto& g : groups(r, Preset())) { h += 2 * GPAD + GGAP + ROW * g.rows.size(); for (auto& q : g.rows) if (q.gap) h += 8; } return h - GGAP; }
static RECT pcieHit; static bool pcieHover = false;   // the row that opens the PCIe list
static void drawReadings(const Pen2& p, const Readings& r, double x, double y, double w, const Preset& lim, bool graphs, bool live = false) {
    int L[3] = { lim.core, lim.hot, lim.vram }; const UINT RT = DT_RIGHT | DT_VCENTER | DT_SINGLELINE;
    for (auto& g : groups(r, lim)) {
        double h = 2 * GPAD + ROW * g.rows.size(); for (auto& q : g.rows) if (q.gap) h += 8; RECT b = p.rc(x, y, w, h); int t = max(1, p.px(1.5)); fill(p.dc, b, g.color); InflateRect(&b, -t, -t); fill(p.dc, b, C_BG); double yy = y + GPAD, xi = x + 11, wi = w - 22;
        for (auto& q : g.rows) {
            if (q.gap) yy += 8; bool off = q.value == NR; int vf = off ? F13 : F14B; double vw = p.width(q.value, vf), lw = p.width(q.name, F13);
            if (q.open && live) {                                      // looks and works like a button
                pcieHit = p.rc(x + 2, yy, w - 4, ROW); if (pcieHover) fill(p.dc, pcieHit, C_HOVER); const double aw = 14; Gdiplus::Graphics gr(p.dc); gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); COLORREF tint = q.hot ? C_RED : C_GOLD; Gdiplus::Pen n(Gdiplus::Color(GetRValue(tint), GetGValue(tint), GetBValue(tint)), (float)(1.7 * p.s));
                RECT c = p.rc(xi + wi - 7, yy + ROW / 2 - 4, 5, 8); gr.DrawLine(&n, (float)c.left, (float)c.top, (float)c.right, (c.top + c.bottom) / 2.f); gr.DrawLine(&n, (float)c.right, (c.top + c.bottom) / 2.f, (float)c.left, (float)c.bottom);
                p.text(q.name, F13, tint, xi, yy, wi - vw - aw - 6, ROW); p.text(q.value, vf, off ? C_MUTED : q.hot ? C_RED : C_TEXT, xi, yy, wi - aw, ROW, RT); yy += ROW; continue;
            }
            p.text(q.name, F13, C_TEXT, xi, yy, wi - vw - 6, ROW); p.text(q.value, vf, off ? C_MUTED : q.hot ? C_RED : C_TEXT, xi, yy, wi, ROW, RT);
            if (!q.extra.empty()) p.text(q.extra, q.extra == NR ? F13 : F14B, q.extra == NR ? C_MUTED : C_TEXT, xi, yy, wi - 98, ROW, RT);
            if (graphs && q.graph >= 0 && !off && hist[q.graph].size() > 1) {
                auto& hh = hist[q.graph]; int lm = L[q.graph]; float top = (float)lm; for (float z : hh) top = max(top, z); top *= 1.08f; Gdiplus::Graphics gr(p.dc); gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                double gx = xi + max(lw + 12, 100.0); RECT c = p.rc(gx, yy + 3, xi + wi - 56 - gx, ROW - 6); float H = (float)(c.bottom - c.top) - 2, bw = (float)(c.right - c.left); auto Y = [&](float z) { return c.top + 1 + H * (1 - z / top); };
                if (lm) { Gdiplus::Pen d(Gdiplus::Color(0xff, 0x7a, 0x5c), (float)max(1.0, p.s)); d.SetDashStyle(Gdiplus::DashStyleDash); gr.DrawLine(&d, (float)c.left, Y((float)lm), (float)c.right, Y((float)lm)); }
                std::vector<Gdiplus::PointF> pt; for (size_t k = 0; k < hh.size(); k++) pt.push_back({ c.left + bw * k / (hh.size() - 1), Y(max(0.f, hh[k])) });
                Gdiplus::Pen z(Gdiplus::Color(0xff, 0xb1, 0x3d), (float)(1.5 * p.s)); gr.DrawLines(&z, pt.data(), (int)pt.size());
            }
            yy += ROW;
        }
        y += h + GGAP;
    }
}

// ----------------------------------------------------------- log on the screen
struct LogLine { std::wstring time, text; COLORREF color; };
static std::vector<LogLine> logLines;
static void logPut(HWND e, const LogLine& n, bool first) {
    auto add = [&](const std::wstring& t, COLORREF c) { CHARRANGE a = { 0x7fffffff, 0x7fffffff }; SendMessageW(e, EM_EXSETSEL, 0, (LPARAM)&a); CHARFORMAT2W f = {}; f.cbSize = sizeof f; f.dwMask = CFM_COLOR; f.crTextColor = c; SendMessageW(e, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&f); SendMessageW(e, EM_REPLACESEL, 0, (LPARAM)t.c_str()); };
    add((first ? L"" : L"\r\n") + n.time + L"  ", C_MUTED); add(n.text, n.color);
}
static void logShow() { HWND e = ctl(ID_LOG); if (!e) return; SendMessageW(e, WM_SETREDRAW, 0, 0); SetWindowTextW(e, L""); SendMessageW(e, WM_SETFONT, (WPARAM)fonts[F12], 0); for (size_t i = 0; i < logLines.size(); i++) logPut(e, logLines[i], i == 0); SendMessageW(e, WM_SETREDRAW, 1, 0); InvalidateRect(e, nullptr, TRUE); SendMessageW(e, WM_VSCROLL, SB_BOTTOM, 0); }
static void fileEvent(const std::wstring& t, bool error);
static void addLog(const std::wstring& t, COLORREF c = C_TEXT) {
    if (c != C_MUTED) fileEvent(t, c == C_RED);
    SYSTEMTIME n; GetLocalTime(&n); logLines.push_back({ fmt(L"%02d:%02d:%02d", n.wHour, n.wMinute, n.wSecond), t, c }); if (logLines.size() > 1000) { logLines.erase(logLines.begin(), logLines.begin() + 300); logShow(); return; }
    HWND e = ctl(ID_LOG); if (!e) return; bool reading = GetFocus() == e; CHARRANGE keep; POINT at; if (reading) { SendMessageW(e, EM_EXGETSEL, 0, (LPARAM)&keep); SendMessageW(e, EM_GETSCROLLPOS, 0, (LPARAM)&at); SendMessageW(e, WM_SETREDRAW, 0, 0); }
    logPut(e, logLines.back(), logLines.size() == 1); if (reading) { SendMessageW(e, EM_EXSETSEL, 0, (LPARAM)&keep); SendMessageW(e, EM_SETSCROLLPOS, 0, (LPARAM)&at); SendMessageW(e, WM_SETREDRAW, 1, 0); InvalidateRect(e, nullptr, TRUE); } else SendMessageW(e, WM_VSCROLL, SB_BOTTOM, 0);
}

// -------------------------------------------------------------------- layout
static const double LW = 268, CW = LW + 15 + RW + 16, MENU_H = 36, STAT_H = 33; static double CH_ = 800;
static bool customSize() { for (auto& s : SIZES) if (s.w == P().w && s.h == P().h) return false; return true; }
static bool showCustom = false;
static ULONGLONG limitTyped = 0;   // typing 84 passes through 8, so limits wait until the typing is over
struct Item { int id; double x, y, w, h; };
static double yLimits, yLog, logH, yLabels[3];
static const double FH = 34, FW = 54;
static void layout() {
    double x = 16, w = LW - 32, y = MENU_H + 14, h2 = (w - 10) / 2, xr = x + h2 + 10; std::vector<Item> it; it.push_back({ ID_GPU, x, y, w, FH }); y += FH + 10;
    it.push_back({ ID_BURN, x, y, h2, 116 }); it.push_back({ ID_MEM, xr, y, h2, 116 }); y += 126; yLabels[0] = y; y += 21;
    it.push_back({ ID_SIZE, x, y, w - 86, FH }); it.push_back({ ID_TOGGLE, x + w - 80, y, 80, FH }); y += FH + 8;
    if (showCustom) { yLabels[1] = y; y += 21; it.push_back({ ID_CW, x, y, FW, FH }); it.push_back({ ID_CH, xr, y, FW, FH }); y += FH + 8; } else yLabels[1] = -1;
    yLabels[2] = y; y += 21; it.push_back({ ID_PRESET, x, y, w, FH }); y += FH + 6; it.push_back({ ID_SAVEAS, x, y, 92, FH }); it.push_back({ ID_DEFAULT, x + 98, y, w - 98, FH }); y += FH + 12;
    yLimits = y; y += 22 + 21; it.push_back({ ID_CORE, x, y, FW, FH }); it.push_back({ ID_HOT, xr, y, FW, FH }); y += FH + 8 + 21; it.push_back({ ID_VRAM, x, y, FW, FH }); it.push_back({ ID_MIN, xr, y, FW, FH }); y += FH + 12;
    it.push_back({ ID_EXPORT, x, y, w, FH }); y += FH + 12; yLog = y; it.push_back({ ID_LOGSW, x + w - 122, y - 2, 122, 24 }); y += 26;
    CH_ = max(y + 104 + 14, MENU_H + 14 + readingsHeight(rd) + 14) + STAT_H; logH = CH_ - STAT_H - 14 - y; it.push_back({ ID_LOG, x + 7, y + 5, w - 9, logH - 10 });
    ShowWindow(ctl(ID_CW), showCustom ? SW_SHOW : SW_HIDE); ShowWindow(ctl(ID_CH), showCustom ? SW_SHOW : SW_HIDE);
    for (auto& i : it) {
        HWND c = ctl(i.id); if (i.id == ID_CW || i.id == ID_CH || (i.id >= ID_CORE && i.id <= ID_MIN)) MoveWindow(c, X(i.x + 9), X(i.y + 8), X(i.w - 12), X(19), TRUE);
        else if (i.id == ID_GPU || i.id == ID_SIZE || i.id == ID_PRESET) { SendMessageW(c, CB_SETITEMHEIGHT, (WPARAM)-1, X(i.h) - 6); SendMessageW(c, CB_SETITEMHEIGHT, 0, X(28)); MoveWindow(c, X(i.x), X(i.y), X(i.w), X(i.h) + X(28) * 17 + 4, TRUE); SendMessageW(c, CB_SETDROPPEDWIDTH, X(i.id == ID_GPU ? 330 : 236), 0); RECT r; GetWindowRect(c, &r); int d = X(i.h) - (int)(r.bottom - r.top); if (d) SendMessageW(c, CB_SETITEMHEIGHT, (WPARAM)-1, X(i.h) - 6 + d); }
        else MoveWindow(c, X(i.x), X(i.y), X(i.w), X(i.h), TRUE);
    }
    InvalidateRect(wnd, nullptr, FALSE);
}
static RECT workArea(HWND h) { MONITORINFO m = { sizeof m }; GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &m); return m.rcWork; }
static UINT dpiOf(HWND h) { static auto f = (UINT(WINAPI*)(HWND))(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"); UINT d = f ? f(h) : 0; return d ? d : 96; }
static void fitWindow() {                               // keeps everything visible, also on short screens
    sc = dpiOf(wnd) / 96.0; layout(); RECT c, o; GetClientRect(wnd, &c); GetWindowRect(wnd, &o); int bx = (o.right - o.left) - c.right, by = (o.bottom - o.top) - c.bottom; RECT wa = workArea(wnd);
    sc = min(sc, max(0.6, (wa.bottom - wa.top - by) / CH_)); makeFonts(fonts, sc); layout();
    for (HWND h = GetWindow(wnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) if (GetDlgCtrlID(h) != ID_LOG) SendMessageW(h, WM_SETFONT, (WPARAM)fonts[F14], TRUE);
    layout(); logShow();
    int w = X(CW) + bx, h = X(CH_) + by, x = o.left, y = o.top; if (y + h > wa.bottom) y = max((int)wa.top, (int)wa.bottom - h); SetWindowPos(wnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
static void darkFrame(HWND h) { BOOL on = TRUE; DwmSetWindowAttribute(h, 20, &on, sizeof on); COLORREF c = C_PANEL; DwmSetWindowAttribute(h, 35, &c, sizeof c); }

static const wchar_t* MENUS[5] = { L"File", L"Edit", L"View", L"Settings", L"Help" };
static RECT menuRect(HDC dc, int i) { Pen2 p{ dc, fonts, sc }; double x = 8; for (int k = 0; k < i; k++) x += p.width(MENUS[k], F14) + 26; return p.rc(x, 4, p.width(MENUS[i], F14) + 24, 28); }

static const wchar_t* SCENE_NAME = L"3D scene";
static std::wstring clockText(double s) { int t = (int)s; return t >= 3600 ? fmt(L"%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60) : fmt(L"%d:%02d", t / 60, t % 60); }
static std::wstring errText(uint64_t n, const wchar_t* what) { return num((double)n) + L" " + what + (n == 1 ? L" error" : L" errors"); }
// What a running test is doing: 0 = it runs, 1 = it is being prepared, 2 = Automatic is still trying the loads
static int gpuPhase() {
    if (!test.g) return 0; if (!g_burn.fresh) return 1; std::wstring n = g_burn.getNote(); if (n.empty() || n.rfind(L"Preparing", 0) == 0) return 1;
    return n.rfind(L"Trying", 0) == 0 ? 2 : n.find(SCENE_NAME) != std::wstring::npos && n.find(L"because") == std::wstring::npos && !g_sceneFull ? 1 : 0;
}
static int memPhase() { return test.m && (!g_mem.fresh || g_mem.getNote().empty() || g_mem.getNote().rfind(L"Filling", 0) == 0) ? 1 : 0; }
static std::wstring gpuErr() { return test.gErr ? errText(test.gErr, L"math") + (test.sErr ? L", " + num((double)test.sErr) + L" picture" : L"") : errText(test.sErr, L"picture"); }

static void paintMain(HDC out) {
    RECT c; GetClientRect(wnd, &c); HDC dc = CreateCompatibleDC(out); HBITMAP bm = CreateCompatibleBitmap(out, c.right, c.bottom); HGDIOBJ ob = SelectObject(dc, bm); fill(dc, c, C_BG); Pen2 p{ dc, fonts, sc };
    fill(dc, p.rc(0, 0, CW + 2, MENU_H - 1), C_BAR); p.line(0, MENU_H - 1, CW + 2, C_LINE);
    for (int i = 0; i < 5; i++) { RECT r = menuRect(dc, i); if (menuOpen == i) fill(dc, r, C_HOVER); SelectObject(dc, fonts[F14]); SetTextColor(dc, C_TEXT); SetBkMode(dc, TRANSPARENT); DrawTextW(dc, MENUS[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
    double x = 16, w = LW - 32, h2 = (w - 10) / 2, xr = x + h2 + 10; p.text(L"3D size", F14, C_TEXT, x, yLabels[0], w, 18); p.text(L"Preset", F14, C_TEXT, x, yLabels[2], w, 18);
    auto field = [&](double fx, double fy, const wchar_t* label, const wchar_t* unit, int id, bool dead) { p.text(label, F13, C_TEXT, fx, fy, h2, 18); frame(dc, p.rc(fx, fy + 21, FW, FH), GetFocus() == ctl(id) ? C_GOLD : C_EDGE, C_BAR); p.text(dead ? L"no sensor" : unit, dead ? F12 : F13, C_MUTED, fx + FW + 5, fy + 21, h2 - FW - 5, FH); };
    if (showCustom) { field(x, yLabels[1], L"Custom width", L"px", ID_CW, false); field(xr, yLabels[1], L"Custom height", L"px", ID_CH, false); }
    p.text(L"Stops by itself at any of these. 0 = off.", F13, C_MUTED, x, yLimits, w, 17); bool any = rd.when > 0; double y = yLimits + 22;
    field(x, y, L"Max GPU core", L"°C", ID_CORE, any && P().core && !rd.core); field(xr, y, L"Max hot spot", L"°C", ID_HOT, any && P().hot && !rd.hot); y += FH + 29; field(x, y, L"Max GPU memory", L"°C", ID_VRAM, any && P().vram && !rd.vram); field(xr, y, L"Stop after", L"min", ID_MIN, false);
    p.text(L"Log", F14, C_TEXT, x, yLog, 60, 20); frame(dc, p.rc(x, yLog + 26, w, logH), C_EDGE, C_BAR);
    RECT v = p.rc(LW, MENU_H, 1, CH_ - MENU_H - STAT_H); fill(dc, v, C_LINE); drawReadings(p, rd, LW + 15, MENU_H + 14, RW, P(), cfg.graphs, true);
    double sy = CH_ - STAT_H; p.line(0, sy, CW + 2, C_LINE); if (int ph = max(gpuPhase(), memPhase())) p.text(ph == 2 ? L"Trying each load for a few seconds to find the heaviest" : L"Preparing the test, please wait", F13, C_GOLD, 16, sy, CW - 32, STAT_H); else p.text(cfgWritable ? L"Settings saved in nwrgputester.ini" : L"Settings can't be saved in this folder. Move the program to a folder you can write to.", F13, cfgWritable ? C_MUTED : C_RED, 16, sy, CW - 32, STAT_H);
    std::wstring lf = cfg.logFile.substr(cfg.logFile.find_last_of(L"\\/") + 1); if (cfgWritable) p.text(!cfg.log ? L"Not writing a log file" : !logErr.empty() ? logErr : L"Writing to " + lf, F13, cfg.log && !logErr.empty() ? C_RED : C_MUTED, 240, sy, CW - 256, STAT_H, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    BitBlt(out, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY); SelectObject(dc, ob); DeleteObject(bm); DeleteDC(dc);
}
static void drawButton(DRAWITEMSTRUCT* d, HFONT* f, double s) {
    HDC dc = d->hDC; RECT r = d->rcItem; bool dis = d->itemState & ODS_DISABLED, down = d->itemState & ODS_SELECTED, big = d->CtlID == ID_BURN || d->CtlID == ID_MEM, on = d->CtlID == ID_BURN ? test.g : d->CtlID == ID_MEM ? test.m : false;
    bool star = d->CtlID == ID_DEFAULT && d->hwndItem == ctl(ID_DEFAULT), isDef = star && P().name == cfg.def; HFONT old = (HFONT)SelectObject(dc, f[F14B]); wchar_t t[128]; GetWindowTextW(d->hwndItem, t, 128); COLORREF ink = on ? C_INK : dis ? C_EDGE2 : C_TEXT; RECT full = r;
    if (isDef) { fill(dc, r, C_BG); ink = C_GOLD; } else frame(dc, r, on ? C_GOLD : dis ? C_LINE : d->itemState & ODS_FOCUS ? C_GOLD : big ? C_EDGE2 : C_EDGE, on ? C_GOLD : down ? C_HOVER : big ? C_PANEL : C_BAR);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, ink);
    if (d->CtlID == ID_LOGO) {
        fill(dc, r, C_BG); HRSRC q = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_LOGO), RT_RCDATA); IStream* st = SHCreateMemStream((const BYTE*)LockResource(LoadResource(nullptr, q)), SizeofResource(nullptr, q));
        if (st) { { Gdiplus::Bitmap b(st); Gdiplus::Graphics g(dc); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality); g.DrawImage(&b, (INT)r.left, (INT)r.top, (INT)(r.right - r.left), (INT)(r.bottom - r.top)); } st->Release(); } SelectObject(dc, old); return;
    }
    if (d->CtlID == ID_TUBE || d->CtlID == ID_SITE) {                 // a link
        fill(dc, r, C_BG); SelectObject(dc, f[F14]); SetTextColor(dc, C_GOLD); DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX); SIZE z; GetTextExtentPoint32W(dc, t, (int)wcslen(t), &z);
        RECT u = { (r.left + r.right - z.cx) / 2, (r.top + r.bottom + z.cy) / 2 - 1, 0, 0 }; u.right = u.left + z.cx; u.bottom = u.top + max(1, (int)s); fill(dc, u, C_GOLD); if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) { SetTextColor(dc, C_TEXT); SetBkColor(dc, C_BG); DrawFocusRect(dc, &full); } SelectObject(dc, old); return;
    }
    if (d->CtlID == ID_LOGSW && d->hwndItem == ctl(ID_LOGSW)) {      // a switch
        fill(dc, r, C_BG); SetTextColor(dc, C_TEXT); SelectObject(dc, f[F13]); RECT q = r; q.right -= (int)(40 * s); DrawTextW(dc, L"Write to log", -1, &q, DT_RIGHT | DT_VCENTER | DT_SINGLELINE); float hh = (float)(16 * s), ww = (float)(32 * s), x0 = r.right - ww - 1, y0 = (r.top + r.bottom - hh) / 2; COLORREF c = cfg.log ? C_GOLD : C_EDGE;
        { Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); Gdiplus::GraphicsPath gp; gp.AddArc(x0, y0, hh, hh, 90, 180); gp.AddArc(x0 + ww - hh, y0, hh, hh, 270, 180); gp.CloseFigure(); Gdiplus::SolidBrush b(Gdiplus::Color(GetRValue(c), GetGValue(c), GetBValue(c))), k(cfg.log ? Gdiplus::Color(0x1b, 0x14, 0x08) : Gdiplus::Color(0xf1, 0xee, 0xe9)); g.FillPath(&b, &gp); float m = (float)(3 * s); g.FillEllipse(&k, cfg.log ? x0 + ww - hh + m : x0 + m, y0 + m, hh - 2 * m, hh - 2 * m); }
        if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) { SetTextColor(dc, C_TEXT); SetBkColor(dc, C_BG); DrawFocusRect(dc, &full); } SelectObject(dc, old); return;
    }
    if (big) {
        std::wstring sub; bool g = d->CtlID == ID_BURN; bool ran = g ? test.gRan : test.mRan; if (ran) sub = clockText(on ? nowSec() - (g ? test.g0 : test.m0) : g ? test.gT : test.mT) + L", " + num((double)(g ? test.gErr + test.sErr : test.mErr)) + ((g ? test.gErr + test.sErr : test.mErr) == 1 ? L" error" : L" errors");
        if (int ph = on ? g ? gpuPhase() : memPhase() : 0) sub = std::wstring(ph == 2 ? L"Finding max load" : L"Preparing") + std::wstring(1 + GetTickCount() / 500 % 3, L'.');
        uint64_t e = g ? test.gErr + test.sErr : test.mErr; int top = r.top + (int)((sub.empty() ? 26 : 9) * s), lh = (int)(31 * s); SelectObject(dc, f[FC30]); std::wstring n = t; size_t sp = n.find(L' ');
        for (int k = 0; k < 2; k++) { RECT a = { r.left, top + k * lh, r.right, top + (k + 1) * lh }; std::wstring q = k ? n.substr(sp + 1) : n.substr(0, sp); DrawTextW(dc, q.c_str(), -1, &a, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX); }
        size_t cm = sub.find(L", "); if (cm != std::wstring::npos) sub.replace(cm, 2, L"\n"); SelectObject(dc, f[F12]); if (e && !on) SetTextColor(dc, C_RED); RECT b = r; InflateRect(&b, -(int)(3 * s), 0); b.top = top + 2 * lh + (int)(3 * s); DrawTextW(dc, sub.c_str(), -1, &b, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    } else {
        if (star) {
            SIZE z; GetTextExtentPoint32W(dc, t, (int)wcslen(t), &z); int iw = (int)(16 * s), gap = (int)(8 * s), x0 = isDef ? r.left + (int)(4 * s) : (r.left + r.right - z.cx - iw - gap) / 2, cy = (r.top + r.bottom) / 2; Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); Gdiplus::PointF q[10];
            for (int i = 0; i < 10; i++) { float a = -1.5707963f + i * 0.62831853f, rr = (i & 1 ? 0.45f : 1.f) * iw * 0.52f; q[i] = { x0 + iw / 2.f + cosf(a) * rr, cy + sinf(a) * rr }; }
            Gdiplus::Color col(GetRValue(ink), GetGValue(ink), GetBValue(ink)); if (isDef) { Gdiplus::SolidBrush b(col); g.FillPolygon(&b, q, 10); } else { Gdiplus::Pen b(col, (float)(1.5 * s)); g.DrawPolygon(&b, q, 10); } r.left = x0 + iw + gap; DrawTextW(dc, t, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        } else DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT) && (on || isDef)) { InflateRect(&full, -(int)(4 * s), -(int)(4 * s)); SetTextColor(dc, ink); SetBkColor(dc, on ? C_GOLD : C_BG); DrawFocusRect(dc, &full); }
    SelectObject(dc, old);
}
static LRESULT CALLBACK comboProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_MOUSEWHEEL && !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0)) return 0;     // scrolling past must not change a setting
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); double s = sc; frame(dc, r, GetFocus() == h ? C_GOLD : C_EDGE, C_BAR); int i = (int)SendMessageW(h, CB_GETCURSEL, 0, 0); std::wstring t;
        if (i >= 0) { t.resize(SendMessageW(h, CB_GETLBTEXTLEN, i, 0) + 1); SendMessageW(h, CB_GETLBTEXT, i, (LPARAM)&t[0]); t.pop_back(); }
        HGDIOBJ o = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0)); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, IsWindowEnabled(h) ? C_TEXT : C_EDGE2); RECT q = r; q.left += (int)(10 * s); q.right -= (int)(28 * s); DrawTextW(dc, t.c_str(), -1, &q, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        { Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); Gdiplus::Pen p(Gdiplus::Color(0xf1, 0xee, 0xe9), (float)(1.6 * s)); float cx = r.right - (float)(16 * s), cy = r.bottom / 2.f, k = (float)(4 * s); g.DrawLine(&p, cx - k, cy - k / 2, cx, cy + k / 2); g.DrawLine(&p, cx, cy + k / 2, cx + k, cy - k / 2); }
        SelectObject(dc, o); EndPaint(h, &ps); return 0;
    }
    LRESULT r = DefSubclassProc(h, m, w, l); if (m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ENABLE || m == CB_SETCURSEL) InvalidateRect(h, nullptr, FALSE); return r;
}
static LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if ((m == WM_KEYDOWN && (w == VK_UP || w == VK_DOWN)) || (m == WM_MOUSEWHEEL && GetFocus() == h)) { wchar_t t[16]; GetWindowTextW(h, t, 16); int up = m == WM_KEYDOWN ? w == VK_UP : GET_WHEEL_DELTA_WPARAM(w) > 0; SetWindowTextW(h, fmt(L"%d", max(0, _wtoi(t) + (up ? 1 : -1))).c_str()); SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
    LRESULT r = DefSubclassProc(h, m, w, l); if (m == WM_SETFOCUS || m == WM_KILLFOCUS) InvalidateRect(GetParent(h), nullptr, FALSE); return r;
}
static LRESULT CALLBACK logProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) { if (m == WM_KEYDOWN && (w == VK_ESCAPE || w == VK_RETURN || w == VK_TAB)) return 0; if (m == WM_GETDLGCODE) return DLGC_WANTARROWS; return DefSubclassProc(h, m, w, l); }
static bool drawListItem(DRAWITEMSTRUCT* d) {
    if (d->CtlType != ODT_COMBOBOX) return false; if ((int)d->itemID < 0) return true; std::wstring t(SendMessageW(d->hwndItem, CB_GETLBTEXTLEN, d->itemID, 0) + 1, 0); SendMessageW(d->hwndItem, CB_GETLBTEXT, d->itemID, (LPARAM)&t[0]);
    fill(d->hDC, d->rcItem, d->itemState & ODS_SELECTED ? C_HOVER : C_PANEL); SetTextColor(d->hDC, C_TEXT); SetBkMode(d->hDC, TRANSPARENT); RECT r = d->rcItem; r.left += X(10); DrawTextW(d->hDC, t.c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX); return true;
}

// ------------------------------------------------------------------- dialogs
struct Dlg { HWND h = nullptr; HFONT f[FCOUNT] = {}; double s = 1; int result = 0; std::function<bool(Dlg&)> ok; std::function<void(int)> link; int px(double v) { return (int)lround(v * s); } };
static LRESULT CALLBACK dlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Dlg* d = (Dlg*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_NCCREATE: SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams); break;
    case WM_DRAWITEM: { auto* i = (DRAWITEMSTRUCT*)l; if (drawListItem(i)) return TRUE; drawButton(i, d->f, d->s); return TRUE; }
    case WM_MEASUREITEM: ((MEASUREITEMSTRUCT*)l)->itemHeight = X(28); return TRUE;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: { bool st = m == WM_CTLCOLORSTATIC && GetDlgCtrlID((HWND)l) != 50; SetTextColor((HDC)w, C_TEXT); SetBkColor((HDC)w, st ? C_BG : C_BAR); return (LRESULT)(st ? brBg : brField); }
    case WM_COMMAND: if (LOWORD(w) == IDOK) { if (!d->ok || d->ok(*d)) d->result = 1; } else if (LOWORD(w) == IDCANCEL) d->result = 2; else if (d->link && (LOWORD(w) == ID_TUBE || LOWORD(w) == ID_SITE) && HIWORD(w) == BN_CLICKED) d->link(LOWORD(w)); return 0;
    case WM_SETCURSOR: { int id = GetDlgCtrlID((HWND)w); if (id == ID_TUBE || id == ID_SITE) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; } break; }
    case WM_CLOSE: d->result = 2; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static HWND add(Dlg& d, const wchar_t* cls, const wchar_t* text, DWORD st, int id, double x, double y, double w, double h, DWORD ex = 0) { HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | st, d.px(x), d.px(y), d.px(w), d.px(h), d.h, (HMENU)(INT_PTR)id, inst, nullptr); SendMessageW(c, WM_SETFONT, (WPARAM)d.f[F14], TRUE); return c; }
static bool runDialog(Dlg& d, const std::wstring& title, double w, double h, std::function<void(Dlg&)> build) {
    d.s = sc; makeFonts(d.f, d.s); RECT r = { 0, 0, d.px(w), d.px(h) }, o; DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU; AdjustWindowRectEx(&r, st, FALSE, WS_EX_DLGMODALFRAME); GetWindowRect(wnd, &o); int W_ = r.right - r.left, H_ = r.bottom - r.top;
    d.h = CreateWindowExW(WS_EX_DLGMODALFRAME | (cfg.top ? WS_EX_TOPMOST : 0), L"NwrDialog", title.c_str(), st, (o.left + o.right - W_) / 2, max(0, (int)(o.top + o.bottom - H_) / 2), W_, H_, wnd, nullptr, inst, &d); darkFrame(d.h); build(d);
    EnableWindow(wnd, FALSE); ShowWindow(d.h, SW_SHOW); HWND first = GetNextDlgTabItem(d.h, nullptr, FALSE); if (first) SetFocus(first); MSG m; while (!d.result && GetMessageW(&m, nullptr, 0, 0) > 0) { if (!IsDialogMessageW(d.h, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    EnableWindow(wnd, TRUE); SetForegroundWindow(wnd); DestroyWindow(d.h); for (auto f : d.f) DeleteObject(f); return d.result == 1;
}
static void message(const std::wstring& title, const std::wstring& text, double w = 560, double h = 420) {
    Dlg d; std::wstring t; for (wchar_t c : text) { if (c == L'\n' && (t.empty() || t.back() != L'\r')) t += L'\r'; t += c; }
    runDialog(d, title, w, h, [&](Dlg& q) { add(q, L"BUTTON", L"Close", BS_OWNERDRAW | WS_TABSTOP, IDCANCEL, w - 118, h - 56, 100, 40); HWND e = add(q, L"EDIT", t.c_str(), ES_MULTILINE | ES_READONLY | WS_VSCROLL | WS_TABSTOP, 51, 18, 18, w - 36, h - 88); SendMessageW(e, EM_SETSEL, 0, 0); });
}
static const wchar_t *SITE = L"https://northwestrepair.com", *TUBE = L"https://www.youtube.com/@northwestrepair";
static void about() {
    Dlg d; d.link = [](int id) { ShellExecuteW(wnd, L"open", id == ID_TUBE ? TUBE : SITE, nullptr, nullptr, SW_SHOW); };
    runDialog(d, L"About NWR GPU Tester", 340, 306, [&](Dlg& q) {
        add(q, L"STATIC", L"Northwest Repair logo", SS_OWNERDRAW, ID_LOGO, 96, 20, 148, 148); HWND n = add(q, L"STATIC", L"Northwest Repair", SS_CENTER | SS_NOPREFIX, 63, 10, 180, 320, 30); SendMessageW(n, WM_SETFONT, (WPARAM)q.f[F22B], TRUE);
        add(q, L"BUTTON", L"youtube.com/@northwestrepair", BS_OWNERDRAW | WS_TABSTOP, ID_TUBE, 50, 216, 240, 26); add(q, L"BUTTON", L"northwestrepair.com", BS_OWNERDRAW | WS_TABSTOP, ID_SITE, 80, 243, 180, 26);
        HWND v = add(q, L"STATIC", L"Version " NWR_VERSION, SS_RIGHT, 64, 200, 280, 130, 18); SendMessageW(v, WM_SETFONT, (WPARAM)q.f[F13], TRUE);
    });
}
// The list of PCIe counters. It stays open beside the main window and follows the card live.
static HWND pcieWnd = nullptr; static const double PW = 430, PROW = 19;
static double pcieHeight() { return 64 + 26 + PROW * max((size_t)29, rd.linkErrors.size()) + 92; }
static void pciePaint(HDC dc, RECT rc) {
    double s = rc.bottom / pcieHeight(); static HFONT f[FCOUNT] = {}; static double made = 0; if (made != s) { for (auto& x : f) if (x) DeleteObject(x); makeFonts(f, s); made = s; } Pen2 p{ dc, f, s }; fill(dc, rc, C_BG); const UINT RT = DT_RIGHT | DT_VCENTER | DT_SINGLELINE;
    auto t = linkTotal(rd.linkErrors); p.text(L"PCIe errors in total", F14B, C_TEXT, 16, 12, 240, 26); p.text(t ? num((double)*t) : NR, t ? F22B : F14, !t ? C_MUTED : *t ? C_RED : C_TEXT, 200, 10, PW - 216, 30, RT); p.text(gpu() ? gpu()->name : L"", F13, C_MUTED, 16, 36, PW - 32, 20);
    double y = 64; const double c1 = PW - 16 - 180, cw = 86; fill(dc, p.rc(0, y, PW, 24), C_PANEL); const wchar_t* H[] = { L"Now", L"Lowest", L"Highest" }; p.text(L"Counter", F13B, C_TEXT, 16, y, 150, 24); for (int i = 0; i < 3; i++) p.text(H[i], F13B, C_TEXT, c1 - 78 + i * cw, y, cw, 24, RT); y += 26;
    bool alt = false; for (auto& q : rd.linkErrors) {
        if (alt) fill(dc, p.rc(0, y, PW, PROW), C_BAR); alt = !alt; p.text(q.name, F13, q.error ? C_TEXT : C_MUTED, 16, y, 160, PROW); std::optional<unsigned long long> v[] = { q.now, q.lo, q.hi };
        if (!q.now && !q.hi) p.text(NR, F13, C_MUTED, c1 - 78, y, 3 * cw, PROW, RT); else for (int i = 0; i < 3; i++) p.text(v[i] ? num((double)*v[i]) : L"-", F13B, q.error && v[i] && *v[i] ? C_RED : q.error ? C_TEXT : C_MUTED, c1 - 78 + i * cw, y, cw, PROW, RT);
        y += PROW;
    }
    std::wstring n = !t ? (gpu() && gpu()->vendor == 0x1002 ? L"AMD's driver does not give these counters." : L"This card's driver does not give these counters.") : L"The total leaves out recoveries. They are normal when the link changes speed to save power. One fault can raise several counters. Lowest and highest count from when you opened the program or chose the card.";
    p.text(n, F13, C_MUTED, 16, y + 10, PW - 32, 66, DT_LEFT | DT_WORDBREAK);
}
static LRESULT CALLBACK pcieProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC o = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); HDC dc = CreateCompatibleDC(o); HBITMAP b = CreateCompatibleBitmap(o, r.right, r.bottom); HGDIOBJ q = SelectObject(dc, b); pciePaint(dc, r); BitBlt(o, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY); SelectObject(dc, q); DeleteObject(b); DeleteDC(dc); EndPaint(h, &ps); return 0; }
    case WM_KEYDOWN: if (w == VK_ESCAPE) DestroyWindow(h); return 0;
    case WM_DESTROY: pcieWnd = nullptr; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static void pcieOpen() {
    if (pcieWnd) { SetForegroundWindow(pcieWnd); return; }
    MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &mi); RECT a = mi.rcWork, o, r = { 0, 0, 0, 0 }; DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU; AdjustWindowRectEx(&r, st, FALSE, 0); double s = min(sc, (a.bottom - a.top - (r.bottom - r.top)) / pcieHeight());      // always fits on the screen
    int W_ = (int)lround(PW * s) + r.right - r.left, H_ = (int)lround(pcieHeight() * s) + r.bottom - r.top; GetWindowRect(wnd, &o); int x = max((int)a.left, min((int)o.right + 8, (int)a.right - W_)), y = max((int)a.top, min((int)o.top, (int)a.bottom - H_));
    pcieWnd = CreateWindowExW(cfg.top ? WS_EX_TOPMOST : 0, L"NwrPcie", L"PCIe errors", st, x, y, W_, H_, wnd, nullptr, inst, nullptr); darkFrame(pcieWnd); ShowWindow(pcieWnd, SW_SHOW);
}
static void newCombo(HWND c) { SetWindowSubclass(c, comboProc, 1, 0); }

// ---------------------------------------------------------------- 3D window
static void sceneTitle() { int f = g_sceneFps10; SetWindowTextW(scn, (fmt(L"3D scene, %d × %d", P().w, P().h) + (f ? fmt(f < 100 ? L", %.1f FPS" : L", %.0f FPS", f / 10.0) : L"") + (g_sceneBusy ? L", checking every frame" : L"")).c_str()); }
static RECT visibleRect(HWND h);
static void fitScene() {                                // the inside of the window gets exactly the shape of the 3D size
    if (fullScreen || IsZoomed(scn)) return; RECT wa = workArea(scn), r = { 0, 0, P().w, P().h }, o, v, mv = visibleRect(wnd); AdjustWindowRectEx(&r, GetWindowLongW(scn, GWL_STYLE), FALSE, 0); int bx = r.right - r.left - P().w, by = r.bottom - r.top - P().h, w = 0, h = 0, x = 0, y = 0;
    GetWindowRect(scn, &o); v = visibleRect(scn); auto fit = [&](const RECT& a) { double k = min(1.0, min((double)(a.right - a.left - bx) / P().w, (double)(a.bottom - a.top - by) / P().h)); w = max(1, (int)lround(P().w * k)) + bx; h = max(1, (int)lround(P().h * k)) + by; x = max((int)a.left, min((int)o.left, (int)a.right - w)); y = max((int)a.top, min((int)o.top, (int)a.bottom - h)); };
    RECT a = wa; InflateRect(&a, -(wa.right - wa.left) / 100, -(wa.bottom - wa.top) / 100); fit(a);
    // A large scene goes beside the main window if there is enough room, so the readings stay visible
    RECT q = { x, y, x + w, y + h }, both; if (IntersectRect(&both, &q, &mv) && both.right - both.left > bx + 4 && mv.right > wa.left && (wa.right - mv.right) * 10 > (wa.right - wa.left) * 4) { RECT b = wa; b.left = mv.right - (v.left - o.left); fit(b); }
    SetWindowPos(scn, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
static void setFull(bool on) {
    static WINDOWPLACEMENT wp = { sizeof wp }; if (on == fullScreen) return; fullScreen = on;
    if (on) { GetWindowPlacement(scn, &wp); MONITORINFO m = { sizeof m }; GetMonitorInfoW(MonitorFromWindow(scn, MONITOR_DEFAULTTONEAREST), &m); SetWindowLongW(scn, GWL_STYLE, WS_POPUP | WS_VISIBLE); SetWindowPos(scn, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left, m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED); SetForegroundWindow(scn); }
    else { SetWindowLongW(scn, GWL_STYLE, WS_OVERLAPPEDWINDOW | (cfg.show3d ? WS_VISIBLE : 0)); SetWindowPlacement(scn, &wp); SetWindowPos(scn, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED); }
}
static void applyScene() { if (gpu()) { sceneConfigure(*gpu(), P().w, P().h); sceneHair(P().hair); sceneShow(cfg.show3d); } sceneTitle(); }
static void show3d(bool on) { if (!on) setFull(false); cfg.show3d = on; ShowWindow(scn, on ? SW_SHOWNOACTIVATE : SW_HIDE); SetWindowTextW(ctl(ID_TOGGLE), on ? L"Hide 3D" : L"Show 3D"); applyScene(); saveConfig(); }

// Snapping: edges closer than 12 pixels to another window or the screen edge are pulled together.
static POINT grab; static bool grabbed = false;
static RECT visibleRect(HWND h) { RECT r; if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r); return r; }
static void snapMove(HWND h, RECT* r) {
    if (!cfg.snap || !grabbed) return; POINT c; GetCursorPos(&c); int w = r->right - r->left, ht = r->bottom - r->top; RECT want = { c.x - grab.x, c.y - grab.y, c.x - grab.x + w, c.y - grab.y + ht }, wr, vr = visibleRect(h); GetWindowRect(h, &wr);
    int il = vr.left - wr.left, it = vr.top - wr.top, ir = wr.right - vr.right, ib = wr.bottom - vr.bottom; RECT v = { want.left + il, want.top + it, want.right - ir, want.bottom - ib }; int D = MulDiv(12, dpiOf(h), 96), dx = D + 1, dy = D + 1; auto tx = [&](int d) { if (abs(d) < abs(dx)) dx = d; }; auto ty = [&](int d) { if (abs(d) < abs(dy)) dy = d; };
    RECT wa = workArea(h); tx(wa.left - v.left); tx(wa.right - v.right); ty(wa.top - v.top); ty(wa.bottom - v.bottom);
    struct A { HWND self; std::vector<RECT> v; } a{ h, {} }; EnumWindows([](HWND o, LPARAM p) -> BOOL { auto* q = (A*)p; int cl = 0; if (o != q->self && IsWindowVisible(o) && !IsIconic(o) && !(GetWindowLongW(o, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) && GetWindowTextLengthW(o) > 0 && !(SUCCEEDED(DwmGetWindowAttribute(o, 14, &cl, sizeof cl)) && cl)) q->v.push_back(visibleRect(o)); return TRUE; }, (LPARAM)&a);
    for (auto& o : a.v) {
        if (v.top < o.bottom + D && v.bottom > o.top - D) { tx(o.right - v.left); tx(o.left - v.right); tx(o.left - v.left); tx(o.right - v.right); }
        if (v.left < o.right + D && v.right > o.left - D) { ty(o.bottom - v.top); ty(o.top - v.bottom); ty(o.top - v.top); ty(o.bottom - v.bottom); }
    }
    if (abs(dx) > D) dx = 0; if (abs(dy) > D) dy = 0; OffsetRect(&want, dx, dy); *r = want;
}
static void moveStart(HWND h) { RECT r; GetWindowRect(h, &r); GetCursorPos(&grab); grab.x -= r.left; grab.y -= r.top; grabbed = true; }
static void rememberPlaces() { if (!IsIconic(wnd)) { RECT r; GetWindowRect(wnd, &r); cfg.x = r.left; cfg.y = r.top; } if (IsWindowVisible(scn) && !IsIconic(scn) && !fullScreen && !IsZoomed(scn)) { RECT r; GetWindowRect(scn, &r); cfg.sx = r.left; cfg.sy = r.top; } }
static void onCommand(int id, int code);
static LRESULT CALLBACK scnProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE: if (w != SIZE_MINIMIZED) sceneWindowSize(LOWORD(l), HIWORD(l)); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC o = BeginPaint(h, &ps); if (!sceneDrawsItself()) { RECT r; GetClientRect(h, &r); HDC dc = CreateCompatibleDC(o); HBITMAP b = CreateCompatibleBitmap(o, r.right, r.bottom); HGDIOBJ q = SelectObject(dc, b); scenePaint(dc, r); BitBlt(o, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY); SelectObject(dc, q); DeleteObject(b); DeleteDC(dc); } EndPaint(h, &ps); return 0; }
    case WM_SIZING: {                                      // dragging an edge keeps the shape of the 3D size
        RECT* r = (RECT*)l, a = { 0, 0, 0, 0 }; AdjustWindowRectEx(&a, GetWindowLongW(h, GWL_STYLE), FALSE, 0); int bx = a.right - a.left, by = a.bottom - a.top; double q = (double)P().w / P().h, cw = r->right - r->left - bx, ch = r->bottom - r->top - by;
        if (w == WMSZ_TOP || w == WMSZ_BOTTOM) cw = ch * q; else if (w == WMSZ_LEFT || w == WMSZ_RIGHT) ch = cw / q; else if (cw / q > ch) ch = cw / q; else cw = ch * q;
        double k = max(1.0, max(150 / max(cw, 1.0), 40 / max(ch, 1.0))); int W_ = (int)lround(cw * k) + bx, H_ = (int)lround(ch * k) + by;
        if (w == WMSZ_LEFT || w == WMSZ_TOPLEFT || w == WMSZ_BOTTOMLEFT) r->left = r->right - W_; else r->right = r->left + W_; if (w == WMSZ_TOP || w == WMSZ_TOPLEFT || w == WMSZ_TOPRIGHT) r->top = r->bottom - H_; else r->bottom = r->top + H_; return TRUE;
    }
    case WM_ENTERSIZEMOVE: moveStart(h); return 0;
    case WM_MOVING: snapMove(h, (RECT*)l); return TRUE;
    case WM_EXITSIZEMOVE: grabbed = false; rememberPlaces(); saveConfig(); return 0;
    case WM_CLOSE: show3d(false); return 0;
    case WM_KEYDOWN: if (w == VK_ESCAPE) setFull(false); return 0;
    case WM_LBUTTONDBLCLK: setFull(!fullScreen); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)l)->ptMinTrackSize = { 100, 60 }; ((MINMAXINFO*)l)->ptMaxTrackSize = { 16384, 16384 }; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// --------------------------------------------------------------------- tests
static void captions() {
    SetWindowTextW(ctl(ID_BURN), test.g ? L"Stop GPU" : L"Stress GPU"); SetWindowTextW(ctl(ID_MEM), test.m ? L"Stop memory" : L"Stress memory"); EnableWindow(ctl(ID_EXPORT), test.used); bool can = gpu() && gpu()->clDevice; EnableWindow(ctl(ID_BURN), test.g || can); EnableWindow(ctl(ID_MEM), test.m || can);
    for (int i : { ID_BURN, ID_MEM, ID_EXPORT, ID_DEFAULT }) InvalidateRect(ctl(i), nullptr, FALSE);
}
static void beginTest() {
    if (test.g || test.m) return; test = Test(); test.used = true; test.gpu = gpu()->name; SYSTEMTIME t; GetLocalTime(&t); test.when = fmt(L"%04d-%02d-%02d %02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute); test.w = P().w; test.h = P().h; for (auto& h : hist) h.clear(); histStep = 0.5; histNext = 0;
}
static void counts() { if (test.g) { if (g_burn.fresh) test.gErr = test.gBase + g_burn.errors; test.sErr = g_sceneErrors; test.px = g_scenePixels; std::wstring n = g_burn.fresh ? g_burn.getNote() : L""; if (n.rfind(L"Heaviest", 0) == 0 || n.rfind(L"Load", 0) == 0) test.load = n; } if (test.m && g_mem.fresh) { test.mErr = g_mem.errors; test.passes = g_mem.units; } }
static void stopGpu() { if (!test.g) return; sceneStress(false); g_scenePreparing = false; burnStop(); counts();          // the scene first, so it does not keep the card busy meanwhile
    test.gT = nowSec() - test.g0; test.g = false; addLog(L"GPU stress ended after " + clockText(test.gT) + L", " + gpuErr(), test.gErr + test.sErr ? C_RED : C_TEXT); }
static void stopMem() { if (!test.m) return; memStop(); counts(); test.mT = nowSec() - test.m0; test.m = false; addLog(L"Memory stress ended after " + clockText(test.mT) + L", " + errText(test.mErr, L"memory"), test.mErr ? C_RED : C_TEXT); }
static void power(bool on) { SetThreadExecutionState(ES_CONTINUOUS | (on ? ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : 0)); }
static void stopAll(const std::wstring& why, bool failed) { test.lim = P(); stopGpu(); stopMem(); test.stop = why; test.failed = failed; addLog(why, failed ? C_RED : C_GOLD); power(false); captions(); InvalidateRect(wnd, nullptr, FALSE); }
static void toggleGpu() { if (test.g) { stopGpu(); if (!test.m) { test.stop.clear(); test.lim = P(); power(false); } } else if (gpu()) { beginTest(); test.stop.clear(); test.g = test.gRan = true; test.g0 = nowSec(); test.gBase = test.gErr = test.sErr = 0; addLog(std::wstring(L"GPU stress started, ") + LOAD_NAMES[cfg.method]); sceneStress(true); burnStart(*gpu(), cfg.method); g_scenePreparing = true; power(true); } captions(); InvalidateRect(wnd, nullptr, FALSE); }
static void setMethod(int m) {
    if (m == cfg.method) return; cfg.method = m; saveConfig(); addLog(std::wstring(L"Stress method: ") + LOAD_NAMES[m]); if (!test.g) return;
    burnStop(); counts(); test.gBase = test.gErr; test.load.clear(); burnStart(*gpu(), m);          // the running test goes on with the new method
}
static void toggleMem() {
    if (test.m) { stopMem(); if (!test.g) { test.stop.clear(); test.lim = P(); power(false); } }
    else if (gpu()) { beginTest(); test.stop.clear(); test.m = test.mRan = true; test.m0 = nowSec(); test.mErr = 0; addLog(L"Memory stress started"); uint64_t keep = (cfg.show3d ? (uint64_t)P().w * P().h * 20 + 64000000 : 0) + (test.g ? 0 : 300000000); memStart(*gpu(), keep); power(true); }
    captions(); InvalidateRect(wnd, nullptr, FALSE);
}

// ----------------------------------------------------------------------- log
static double nextLog = 0;
static std::wstring logPath() { return cfg.logFile.find_first_of(L":\\") == std::wstring::npos ? exeDir() + cfg.logFile : cfg.logFile; }
// The log is plain text: one line per event and one line per reading. Lines wait in memory while
// another program holds the file, so nothing is lost.
static std::string logWait;
static std::string logStamp() { SYSTEMTIME n; GetLocalTime(&n); return U(fmt(L"%04d-%02d-%02d %02d:%02d:%02d  ", n.wYear, n.wMonth, n.wDay, n.wHour, n.wMinute, n.wSecond)); }
static void fileEvent(const std::wstring& t, bool error) { if (cfg.log) logWait += logStamp() + (error ? "ERROR  " : "INFO   ") + U(t) + "\r\n"; }
static void logOpen() { std::wstring d = driverVersion(); logWait += (logWait.empty() ? "" : "\r\n"); fileEvent(L"NWR GPU Tester " NWR_VERSION L", " + (gpu() ? gpu()->name : L"no graphics card") + (d.empty() ? L"" : L", driver " + d), false); }
static void flushLog() {
    if (logWait.empty()) return;
    HANDLE t = CreateFileW(logPath().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, 0, nullptr); std::wstring e; DWORD w = 0;
    if (t == INVALID_HANDLE_VALUE) e = L"Waiting, another program holds the log"; else { LARGE_INTEGER z; if (GetFileSizeEx(t, &z) && !z.QuadPart) logWait = "\xEF\xBB\xBF" + logWait; if (WriteFile(t, logWait.data(), (DWORD)logWait.size(), &w, nullptr) && w == logWait.size()) logWait.clear(); else e = L"The log file can't be written"; CloseHandle(t); }
    if (logWait.size() > 8u << 20) logWait.erase(0, logWait.find('\n', 1u << 20) + 1);
    if (e != logErr) { logErr = e; InvalidateRect(wnd, nullptr, FALSE); }
}
static void writeLog() {
    if (!cfg.log || nowSec() < nextLog) { if (cfg.log && logErr.empty()) flushLog(); return; } nextLog = nowSec() + cfg.interval - 0.25;      // the timer is a little uneven
    static double seen = -1; if (rd.when == seen && nowSec() - rd.when < 3) { nextLog = 0; return; } seen = rd.when;
    std::wstring s; auto a = [&](const wchar_t* k, const std::wstring& v) { s += (s.empty() ? L"" : L" | ") + std::wstring(k) + (*k ? L" " : L"") + v; };
    auto v = [&](const wchar_t* k, const Val& q, int width, int d, const wchar_t* u) { a(k, q ? fmt(L"%*.*f", width, d, *q) + u : L"not reported"); };
    if (nowSec() - rd.when > 3) a(L"", fmt(L"The sensors have not answered for %.0f s, last readings:", nowSec() - rd.when));
    v(L"GPU", rd.core, 5, 1, L" C"); v(L"Hot spot", rd.hot, 5, 1, L" C"); v(L"Memory", rd.vram, 5, 1, L" C"); v(L"Load", rd.gpuLoad, 3, 0, L" %"); v(L"Mem ctrl", rd.mcLoad, 3, 0, L" %"); v(L"Core", rd.coreClock, 4, 0, L" MHz"); v(L"Mem", rd.memClock, 5, 0, L" MHz"); v(L"VCore", rd.coreVolt, 5, 3, L" V"); v(L"Mem used", rd.memUsed ? Val(*rd.memUsed / 1048576) : Val(), 6, 0, L" MiB");
    if (rd.fans.empty()) a(L"Fans", L"not reported"); for (size_t i = 0; i < rd.fans.size(); i++) a(fmt(L"Fan %d", (int)i + 1).c_str(), (rd.fans[i].percent ? fmt(L"%3.0f %%", *rd.fans[i].percent) : L"") + (rd.fans[i].rpm ? fmt(L" %4.0f RPM", *rd.fans[i].rpm) : L""));
    auto p = [&](const wchar_t* k, const Val& w, const Val& u) { a(k, !w && !u ? L"not reported" : (w ? fmt(L"%5.1f W", *w) : L"") + (u ? fmt(L" %5.2f V", *u) : L"")); };
    v(L"TDP", rd.tdp, 5, 1, L" %"); v(rd.totalIsChipOnly ? L"GPU chip" : L"Board", rd.totalWatts, 5, 1, L" W"); if (!rd.noRails) p(L"PCIe slot", rd.power.empty() ? Val() : rd.power.back().watts, rd.power.empty() ? Val() : rd.power.back().volts);
    { bool any = false; for (auto& q : plugs(rd)) if (q.used && (q.watts || q.volts)) { p(q.name.c_str(), q.watts, q.volts); any = true; } if (!any && !rd.noRails) a(L"Power connectors", L"not reported"); }
    a(L"PCIe", rd.gen ? link(rd.gen, rd.lanes) : L"not reported"); a(L"PerfCap", rd.perfCap.empty() ? L"not reported" : rd.perfCap.substr(0, rd.perfCap.find(L',')));
    { auto t = linkTotal(rd.linkErrors); a(L"PCIe errors", t ? num((double)*t) : L"not reported"); }
    a(L"Test", test.g && test.m ? L"GPU + memory" : test.g ? L"GPU" : test.m ? L"memory" : L"none"); if (test.g || test.m) a(L"Errors", num((double)(test.gErr + test.sErr + test.mErr))); if (test.g) a(L"Bad pixels", num((double)test.px));
    logWait += logStamp() + "DATA   " + U(s) + "\r\n"; flushLog();
}

// -------------------------------------------------------------- result image
static std::wstring pickFile(bool save, const wchar_t* filter, const std::wstring& name, const wchar_t* ext) { wchar_t b[1024]; wcsncpy(b, name.c_str(), 1023); b[1023] = 0; OPENFILENAMEW o = { sizeof o }; o.hwndOwner = wnd; o.lpstrFilter = filter; o.lpstrFile = b; o.nMaxFile = 1024; o.lpstrDefExt = ext; o.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST : OFN_FILEMUSTEXIST); return (save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o)) ? b : L""; }
static std::vector<std::pair<std::wstring, std::wstring>> resultRows() {
    std::vector<std::pair<std::wstring, std::wstring>> r; auto a = [&](const wchar_t* k, const std::wstring& v) { r.push_back({ k, v }); }; double n = nowSec();
    a(L"GPU stress", test.gRan ? clockText(test.g ? n - test.g0 : test.gT) + (test.g ? L", still running" : L"") : L"Not run"); a(L"Memory stress", test.mRan ? clockText(test.m ? n - test.m0 : test.mT) + fmt(L", %llu full passes", (unsigned long long)test.passes) + (test.m ? L", still running" : L"") : L"Not run");
    if (test.gRan) { a(L"Math errors", num((double)test.gErr)); a(L"Picture errors", num((double)test.sErr)); a(L"Bad pixels", num((double)test.px)); a(L"3D size", fmt(L"%d × %d", test.w, test.h)); } if (test.mRan) a(L"Memory errors", num((double)test.mErr));
    for (int i = 0; i < 3; i++) a((const wchar_t*[]) { L"Highest GPU core", L"Highest hot spot", L"Highest GPU memory" } [i], val(test.maxT[i], L" °C")); a(L"Highest power", val(test.maxW, L" W")); a(L"Average power", test.nW ? num(test.sumW / test.nW) + L" W" : NR); a(L"Highest core clock", val(test.maxClk, L" MHz"));
    if (!test.load.empty()) a(L"Load used", test.load.substr(test.load.find(L':') + 2)); return r;
}
static bool exportJpeg(const std::wstring& path) {
    const double S2 = 1.5, W_ = 750; auto rows = resultRows(); double H_ = max(150 + 27.0 * rows.size() + 60, 96 + readingsHeight(test.last)) + 10; HFONT f[FCOUNT] = {}; makeFonts(f, S2); int w = (int)(W_ * S2), h = (int)(H_ * S2); Gdiplus::Bitmap bmp(w, h, PixelFormat24bppRGB);
    { Gdiplus::Graphics g(&bmp); HDC dc = g.GetHDC(); fill(dc, { 0, 0, w, h }, C_BG); Pen2 p{ dc, f, S2 }; fill(dc, p.rc(0, 0, W_, 78), C_PANEL); p.text(test.gpu, F22B, C_TEXT, 22, 12, 470, 32); p.text(L"NWR GPU Tester result, " + test.when, F14, C_MUTED, 22, 44, 470, 22); uint64_t e = test.gErr + test.sErr + test.mErr; bool run = test.g || test.m; std::wstring v = e ? num((double)e) + (e == 1 ? L" error found" : L" errors found") : test.failed ? L"Test did not finish" : run ? L"No errors so far" : L"No errors found"; p.text(v, F22B, e || test.failed ? C_RED : C_GOLD, 490, 12, W_ - 512, 54, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
      double y = 96; p.text(L"Test", F14B, C_TEXT, 22, y, 380, 18); y += 24; for (auto& q : rows) { double vw = p.width(q.second, F13B); p.text(q.first, F13, C_TEXT, 22, y, 370 - min(vw, 230.0), 26); p.text(q.second, F13B, C_TEXT, 162, y, 230, 26, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS); p.line(22, y + 26, 370, C_LINE); y += 27; } if (!test.stop.empty()) p.text(test.stop, F13, test.failed ? C_RED : C_GOLD, 22, y + 10, 370, 60, DT_LEFT | DT_WORDBREAK);
      drawReadings(p, test.last, 428, 96, RW, run ? P() : test.lim, true); GdiFlush(); g.ReleaseHDC(dc); }
    for (auto x : f) DeleteObject(x); UINT n = 0, z = 0; Gdiplus::GetImageEncodersSize(&n, &z); std::vector<char> b(z); auto* c = (Gdiplus::ImageCodecInfo*)b.data(); Gdiplus::GetImageEncoders(n, z, c); CLSID id = {}; for (UINT i = 0; i < n; i++) if (!wcscmp(c[i].MimeType, L"image/jpeg")) id = c[i].Clsid;
    static const GUID quality = { 0x1d5be4b5, 0xfa4a, 0x452d, { 0x9c, 0xdd, 0x5d, 0xb3, 0x51, 0x05, 0xe7, 0xeb } }; ULONG q = 95; Gdiplus::EncoderParameters ep; ep.Count = 1; ep.Parameter[0] = { quality, 1, Gdiplus::EncoderParameterValueTypeLong, &q }; return bmp.Save(path.c_str(), &id, &ep) == Gdiplus::Ok;
}

// ------------------------------------------------------------------ controls
static void fillPresets() { HWND c = ctl(ID_PRESET); SendMessageW(c, CB_RESETCONTENT, 0, 0); for (size_t i = 0; i < cfg.presets.size(); i++) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)(cfg.presets[i].name + (cfg.presets[i].name == cfg.def && (int)i != curPreset ? L" (default)" : L"")).c_str()); SendMessageW(c, CB_SETCURSEL, curPreset, 0); SetWindowTextW(ctl(ID_DEFAULT), P().name == cfg.def ? L"Default preset" : L"Set as default"); InvalidateRect(ctl(ID_DEFAULT), nullptr, FALSE); }
static void putNum(int id, int v) { wchar_t t[16]; GetWindowTextW(ctl(id), t, 16); if (!t[0] || _wtoi(t) != v) SetWindowTextW(ctl(id), fmt(L"%d", v).c_str()); }
static void showPreset(bool custom) {
    filling = true; fillPresets(); int s = NSIZES; for (int i = 0; i < NSIZES; i++) if (SIZES[i].w == P().w && SIZES[i].h == P().h) s = i; if (custom) s = NSIZES; SendMessageW(ctl(ID_SIZE), CB_SETCURSEL, s, 0); bool was = showCustom; showCustom = s == NSIZES;
    putNum(ID_CW, P().w); putNum(ID_CH, P().h); putNum(ID_CORE, P().core); putNum(ID_HOT, P().hot); putNum(ID_VRAM, P().vram); putNum(ID_MIN, P().minutes); filling = false; if (was != showCustom) fitWindow(); InvalidateRect(wnd, nullptr, FALSE);
}
static void edited(std::function<void(Preset&)> f, bool custom) {     // a change moves to "Custom settings", saved presets stay as they are
    Preset p = P(); f(p); p.name = CUSTOM; curPreset = findPreset(CUSTOM); cfg.presets[curPreset] = p; showPreset(custom); saveConfig();
}
static void setSize(int w, int h, bool custom) { edited([&](Preset& p) { p.w = w; p.h = h; }, custom); applyScene(); fitScene(); if (test.g) { test.w = w; test.h = h; } }
static void savePresetAs() {
    Dlg d; std::wstring name; d.ok = [&](Dlg& q) { wchar_t t[64]; GetDlgItemTextW(q.h, 50, t, 64); name = t; size_t a = name.find_first_not_of(L" "), b = name.find_last_not_of(L" "); name = a == std::wstring::npos ? L"" : name.substr(a, b - a + 1); if (name.empty() || name.find_first_of(L"[]\r\n") != std::wstring::npos || !_wcsicmp(name.c_str(), CUSTOM)) { SetDlgItemTextW(q.h, 52, L"Type another name, without [ or ]."); return false; } return true; };
    if (!runDialog(d, L"Save preset as", 380, 168, [&](Dlg& q) { add(q, L"STATIC", L"Preset name. An existing name is replaced.", 0, 52, 18, 16, 344, 20); HWND e = add(q, L"EDIT", P().name == CUSTOM ? L"" : P().name.c_str(), WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 50, 18, 46, 344, 30); SendMessageW(e, EM_LIMITTEXT, 60, 0); SendMessageW(e, EM_SETSEL, 0, -1); add(q, L"BUTTON", L"Save", BS_OWNERDRAW | WS_TABSTOP, IDOK, 154, 106, 100, 40); add(q, L"BUTTON", L"Cancel", BS_OWNERDRAW | WS_TABSTOP, IDCANCEL, 262, 106, 100, 40); })) return;
    Preset p = P(); p.name = name; int i = findPreset(name); if (i < 0) { i = findPreset(CUSTOM); cfg.presets.insert(cfg.presets.begin() + i, p); } else cfg.presets[i] = p; if (!_wcsicmp(cfg.def.c_str(), name.c_str())) cfg.def = name; curPreset = i; showPreset(false); saveConfig();
}
static void settings() {
    Dlg d; int iv = cfg.interval, cn = cfg.connector; d.ok = [&](Dlg& q) { iv = max(1, min(3600, (int)GetDlgItemInt(q.h, 50, nullptr, FALSE))); cn = (int)SendMessageW(GetDlgItem(q.h, 53), CB_GETCURSEL, 0, 0); return true; };
    if (!runDialog(d, L"Settings", 440, 270, [&](Dlg& q) { add(q, L"STATIC", L"Seconds between log lines", 0, 60, 18, 22, 250, 20); add(q, L"EDIT", fmt(L"%d", iv).c_str(), WS_TABSTOP | WS_BORDER | ES_NUMBER, 50, 338, 16, 84, 30); add(q, L"STATIC", L"Name of the 12 V power connectors", 0, 61, 18, 66, 400, 20); HWND c = add(q, L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_TABSTOP | WS_VSCROLL, 53, 18, 92, 404, 300); newCombo(c); for (auto* s : { L"Automatic", L"8-pin", L"16-pin (12VHPWR)" }) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s); SendMessageW(c, CB_SETITEMHEIGHT, (WPARAM)-1, q.px(34)); SendMessageW(c, CB_SETCURSEL, cn, 0);
        add(q, L"STATIC", L"Cards report volts and watts for each connector, but not which plug it is. Automatic goes by the card's power limit.", 0, 62, 18, 144, 404, 44); add(q, L"BUTTON", L"Save", BS_OWNERDRAW | WS_TABSTOP, IDOK, 214, 210, 100, 40); add(q, L"BUTTON", L"Cancel", BS_OWNERDRAW | WS_TABSTOP, IDCANCEL, 322, 210, 100, 40); })) return;
    cfg.interval = iv; cfg.connector = max(0, cn); g_sensors.connectorType = cfg.connector; saveConfig();
}
static std::wstring readingsText() {
    std::wstring s = L"NWR GPU Tester, " + (gpu() ? gpu()->name : L"") + L"\r\n"; for (int i = 0; i < 3; i++) s += std::wstring(TNAME[i]) + L": " + val(tempOf(rd, i), L" °C") + L"\r\n"; for (auto& p : loadRows(rd)) s += p.first + L": " + p.second + L"\r\n"; s += L"PCIe supported: " + link(rd.genMax, rd.lanesMax) + L"\r\nPCIe running now: " + link(rd.gen, rd.lanes) + L"\r\nPerfCap reason: " + (rd.perfCap.empty() ? NR : rd.perfCap) + L"\r\n";
    if (rd.noRails) s += L"Slot and connectors: " + std::wstring(NR) + L"\r\n"; else for (auto& p : plugs(rd)) s += p.name + L": " + (p.used ? val(p.volts, L" V", 2) + L", " + val(p.watts, L" W") : NR) + L"\r\n"; if (!rd.noRails && !rd.power.empty()) s += L"PCIe slot: " + val(rd.power.back().volts, L" V", 2) + L", " + val(rd.power.back().watts, L" W") + L"\r\n"; s += L"TDP: " + val(rd.tdp, L" %", 1) + (rd.tdpWatts ? L" of " + val(rd.tdpWatts, L" W") : L"") + L"\r\n"; s += (rd.totalIsChipOnly ? L"GPU chip power: " : L"Board power: ") + val(rd.totalWatts, L" W") + L"\r\n"; for (auto& f : rd.fans) s += f.name + L": " + val(f.percent, L" %") + L", " + val(f.rpm, L" RPM") + L"\r\n"; return s;
}
static const wchar_t* HELP_READ = L"GPU core: temperature in the middle of the graphics chip.\n\nHot spot: the hottest point on the chip. It runs higher than the core. On GeForce RTX 50 cards it is only readable when the program runs as administrator.\n\nGPU memory: temperature of the memory chips. Not every card has this sensor.\n\nGPU load and memory controller load: how busy the chip and its memory connection are.\n\nMemory clock: the real chip clock when the memory type is known, as GPU-Z shows it. Otherwise it is the number from the driver.\n\nPCIe link: what the card supports, and what it uses right now. Most cards drop to a slower link when idle to save power, so check it while a test runs.\n\nTDP: the board power in percent of the power limit the card came with. With a raised limit it can go above 100 %. On a laptop it is the limit of the moment, because the laptop shares power between its chips. AMD drivers do not give a limit.\n\nBoard power: everything the card draws, from the slot and all connectors.\n\nConnector 1 to 3 are the 6-pin and 8-pin plugs. 12VHPWR is the 16-pin plug. Drivers do not say which plug is fitted, so if they are mixed up, choose the type in Settings, More settings.\n\nLaptop input: a laptop has no plug on the graphics chip. This is the power it takes from the battery or charger, usually near 20 V on the charger.\n\nStress GPU method: 3D scene only is the default. Automatic needs about a minute: it tries every method, three versions of the 3D scene, and the scene together with a compute load. It writes the watts of each into the log and keeps the highest.\n\n3D size: with the method 3D scene only, a larger scene works the card harder. Automatic also picks the scene when that draws the most power.\n\nHair amount: in the Settings menu. It covers the ring, the balls and the grass, and is saved with the preset. More hair works the card harder. Automatic leaves it alone. On a card that is too slow for it, the program draws fewer layers, so Windows does not reset the driver.\n\nIn the log, gaps between frames is the time the card had no frame to draw. CPU thread is how busy the drawing thread keeps one processor core. Near 100 % means the processor holds the card back.\n\nThe 3D scene follows the real card. The fans turn with its fan reading, slowed down so you can see it. The background turns orange and then dark red as the GPU heats up, and the grass dries from green to yellow. The two chips in front have faces. The GPU follows the hot spot, the memory chip follows the memory temperature, with the same steps. A gray face means that the card does not report that temperature. The face is happy up to 60 °C, smiles up to 80, gets serious up to 85, sad up to 90, dizzy up to 95, sweats up to 98 and is furious above that. The picture shakes from a hot spot of 90 °C, and fire starts at 95 °C. These effects are not errors. A real picture error gets a bright pink frame. View, Heat effects in the 3D scene, turns them off.\n\nPicture errors: under load each frame is drawn twice. A square that differs is counted and outlined in bright pink for three seconds.\n\nMath errors: the same calculations run many times side by side. A different answer is counted.\n\nMemory errors: patterns are written to nearly all free memory and read back. A wrong value is counted.\n\n\"Not reported\" means the card or its driver does not give this reading.";
static const wchar_t* HELP_CAP = L"PerfCap tells you what keeps the card from running faster right now.\n\nIdle: nothing to do, so clocks are low.\n\nPWR: the card is at its power limit. This is what a good stress test should show.\n\nThrm: the card is at its temperature limit and slows down. Check the cooling.\n\nVRel: the card is at the highest voltage that is safe for long use.\n\nVOp: the card is at the highest voltage allowed.\n\nHW: the card slows itself down for protection, for example because of a power problem.\n\nSync: clocks are matched to another card.\n\nSet: someone set a clock limit in software.\n\nCurrent: the card is at its current limit (AMD).\n\n(basic reading): the driver did not name a reason in its full list, so this comes from its shorter list. That list cannot show VRel or VOp.";
static std::wstring cardHelp() {
    if (!gpu()) return L"No graphics card was found."; std::wstring yes, no; auto a = [&](const wchar_t* n, bool ok) { (ok ? yes : no) += std::wstring(L"  ") + n + L"\n"; };
    for (int i = 0; i < 3; i++) a((std::wstring(TNAME[i]) + L" temperature").c_str(), (bool)tempOf(rd, i)); a(L"GPU load", (bool)rd.gpuLoad); a(L"Memory controller load", (bool)rd.mcLoad); a(L"Memory in use", (bool)rd.memUsed); a(L"Core clock", (bool)rd.coreClock); a(L"Memory clock", (bool)rd.memClock); a(L"Core voltage", (bool)rd.coreVolt); a(L"PCIe link", rd.gen && rd.lanes); a(L"PerfCap reason", !rd.perfCap.empty()); a(L"TDP %", (bool)rd.tdp); a(L"Whole board power", rd.totalWatts && !rd.totalIsChipOnly); bool cw = false; for (auto& p : rd.power) cw |= p.used && p.watts; a(L"Volts and watts per connector", cw); a(L"Fans", rd.fansKnown);
    return gpu()->name + L"\n\nReported:\n" + (yes.empty() ? L"  nothing\n" : yes) + L"\nNot reported:\n" + (no.empty() ? L"  nothing missing\n" : no) + (gpu()->clDevice ? L"" : L"\nThis card has no OpenCL driver, so it can't be stressed. Install the full graphics driver from the card maker.\n");
}
static void saveTextFile(const std::wstring& p, const std::wstring& t) { FILE* f = _wfopen(p.c_str(), L"wb"); if (!f) { message(L"Not saved", L"The file could not be written.", 380, 170); return; } std::string s = "\xEF\xBB\xBF" + U(t); fwrite(s.data(), 1, s.size(), f); fclose(f); }

// --------------------------------------------------------------------- menus
struct MI { int id; const wchar_t* text; const wchar_t* key; bool sep, check, dis; };
static bool hotBusy; static std::atomic<bool> hotStop{ false }; static std::thread hotThread; enum { WM_HOTDONE = WM_APP + 40 };
static bool isRtx50() { const Gpu* g = gpu(); return g && g->vendor == 0x10DE && (g->name.find(L"RTX 50") != std::wstring::npos || g->name.find(L"Blackwell") != std::wstring::npos); }
static void hotTest() {
    if (!isRtx50() || hotBusy) return; std::wstring path = exeDir() + L"nwr_hotspot_test.txt";
    if (MessageBoxW(wnd, L"This asks NVIDIA's own display driver for the hot spot of RTX 50 cards, 30 times in 30 seconds. It only reads, and it installs nothing.\n\nNVIDIA does not document this. The driver may refuse, and in the worst case the screen goes black or Windows restarts. Save your work first.\n\nThe program must run as administrator. The result goes into nwr_hotspot_test.txt beside the program.\n\nStart the test?", L"Test the RTX 50 hot spot", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
    std::wstring top = g_sensors.rawReport(cfg.gpu) + L"\r\n" + readingsText(); Gpu g = *gpu(); hotBusy = true; hotStop = false; addLog(L"Hot spot test started, 30 seconds"); if (hotThread.joinable()) hotThread.join();
    hotThread = std::thread([=] { auto* r = new std::wstring; bool ok = hotSpotTest(g, path, top, 30, [] { return g_sensors.get().core; }, hotStop, *r); if (!PostMessageW(wnd, WM_HOTDONE, ok, (LPARAM)r)) delete r; });
}
static std::vector<MI> menuItems(int m) {
    bool can = gpu() != nullptr;
    if (m == 0) return { { ID_SAVEAS, L"Save preset as…", L"Ctrl+S" }, { M_LOADCFG, L"Load config file…", L"Ctrl+O" }, { M_FOLDER, L"Open config folder", L"" }, { M_LOG, L"Log to file", L"Ctrl+L", true, cfg.log }, { M_LOGFILE, L"Choose log file…", L"" }, { ID_EXPORT, L"Export result as JPEG…", L"Ctrl+E", true, false, !test.used }, { M_EXIT, L"Exit", L"Alt+F4", true } };
    if (m == 1) return { { M_COPY, L"Copy readings", L"Ctrl+C", false, false, !can }, { M_RESETLIM, L"Reset temperature limits", L"", true }, { ID_DEFAULT, L"Make this the default preset", L"", false, P().name == cfg.def }, { M_DELPRESET, L"Delete this preset", L"", false, false, P().name == CUSTOM || cfg.presets.size() < 3 } };
    if (m == 2) return { { ID_TOGGLE, L"3D window", L"F2", false, cfg.show3d }, { M_FULL, L"3D window full screen", L"F11", false, fullScreen }, { M_HEAT, L"Heat effects in the 3D scene", L"", false, cfg.heatFx }, { M_SNAP, L"Snap windows", L"", true, cfg.snap }, { M_TOP, L"Always on top", L"", false, cfg.top }, { M_GRAPHS, L"Temperature graphs", L"", false, cfg.graphs }, { M_PCIE, L"PCIe errors…", L"", true }, { M_RESETWIN, L"Reset window positions", L"" } };
    if (m == 3) { std::vector<MI> v = { { 0, L"Stress GPU method", L"", false, false, true } }; for (int i = 0; i < LOAD_COUNT; i++) v.push_back({ M_METHOD + i, LOAD_NAMES[i], i == LOAD_AUTO ? L"finds the highest watts" : L"", false, cfg.method == i }); v.push_back({ 0, L"Hair amount", L"", true, false, true }); for (int i = 0; i < 4; i++) v.push_back({ M_HAIR + i, HAIR[i], i == 3 ? L"works the card hardest" : L"", false, P().hair == i }); v.push_back({ M_SETTINGS, L"More settings…", L"Ctrl+,", true }); return v; }
    return { { M_HELP, L"What the readings mean", L"F1" }, { M_CAPHELP, L"PerfCap reasons explained", L"" }, { M_CARDHELP, L"What this card can report", L"" }, { M_REPORT, L"Save sensor report…", L"", true, false, !can }, { M_HOTTEST, L"Test the RTX 50 hot spot…", L"", false, false, !isRtx50() || hotBusy }, { M_ABOUT, L"About NWR GPU Tester", L"", true } };
}
static int nextMenu; static std::vector<MI> curItems;
static LRESULT CALLBACK menuHook(int c, WPARAM w, LPARAM l) {
    if (c == MSGF_MENU) { MSG* m = (MSG*)l; int go = -1; if (m->message == WM_MOUSEMOVE) { POINT p = m->pt; ScreenToClient(wnd, &p); HDC dc = GetDC(wnd); for (int i = 0; i < 5; i++) { RECT r = menuRect(dc, i); if (PtInRect(&r, p) && i != menuOpen) go = i; } ReleaseDC(wnd, dc); } else if (m->message == WM_KEYDOWN && m->wParam == VK_LEFT) go = (menuOpen + 4) % 5; else if (m->message == WM_KEYDOWN && m->wParam == VK_RIGHT) go = (menuOpen + 1) % 5; if (go >= 0) { nextMenu = go; EndMenu(); return 1; } }
    return CallNextHookEx(nullptr, c, w, l);
}
static void openMenu(int i) {
    int cmd = 0; do {
        nextMenu = -1; menuOpen = i; InvalidateRect(wnd, nullptr, FALSE); UpdateWindow(wnd); curItems = menuItems(i); HMENU m = CreatePopupMenu(); MENUINFO mi = { sizeof mi, MIM_BACKGROUND }; mi.hbrBack = CreateSolidBrush(C_PANEL); SetMenuInfo(m, &mi);
        for (size_t k = 0; k < curItems.size(); k++) { auto& q = curItems[k]; MENUITEMINFOW a = { sizeof a }; a.fMask = MIIM_FTYPE | MIIM_ID | MIIM_DATA | MIIM_STATE; a.fType = MFT_OWNERDRAW; a.wID = q.id; a.dwItemData = k; a.fState = (q.dis ? MFS_DISABLED : 0) | (q.check ? MFS_CHECKED : 0); InsertMenuItemW(m, (UINT)k, TRUE, &a); }
        HDC dc = GetDC(wnd); RECT r = menuRect(dc, i); ReleaseDC(wnd, dc); POINT p = { r.left, r.bottom }; ClientToScreen(wnd, &p); HHOOK h = SetWindowsHookExW(WH_MSGFILTER, menuHook, nullptr, GetCurrentThreadId()); cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, p.x, p.y, wnd, nullptr); UnhookWindowsHookEx(h); DestroyMenu(m); DeleteObject(mi.hbrBack); i = nextMenu;
    } while (i >= 0 && !cmd);
    menuOpen = -1; InvalidateRect(wnd, nullptr, FALSE); if (cmd) onCommand(cmd, 0);
}
static void measureMenu(MEASUREITEMSTRUCT* m) { HDC dc = GetDC(wnd); Pen2 p{ dc, fonts, sc }; auto& q = curItems[m->itemData]; m->itemWidth = X(max(230.0, 40 + p.width(q.text, F14) + 30 + p.width(q.key ? q.key : L"", F13))); m->itemHeight = X(q.sep ? 35 : 34); ReleaseDC(wnd, dc); }
static void drawMenu(DRAWITEMSTRUCT* d) {
    if (d->itemData >= curItems.size()) return; auto& q = curItems[d->itemData]; RECT r = d->rcItem; bool hot = (d->itemState & ODS_SELECTED) && !q.dis; fill(d->hDC, r, hot ? C_HOVER : C_PANEL); if (q.sep) { RECT s = r; s.bottom = s.top + max(1, X(1)); fill(d->hDC, s, C_HOVER); }
    SetBkMode(d->hDC, TRANSPARENT); SelectObject(d->hDC, fonts[F14]); SetTextColor(d->hDC, q.dis ? C_EDGE2 : C_TEXT); RECT t = r; t.left += X(36); DrawTextW(d->hDC, q.text, -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE); if (q.key) { SelectObject(d->hDC, fonts[F13]); SetTextColor(d->hDC, C_MUTED); t.right -= X(14); DrawTextW(d->hDC, q.key, -1, &t, DT_RIGHT | DT_VCENTER | DT_SINGLELINE); }
    if (q.check) { Gdiplus::Graphics g(d->hDC); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); Gdiplus::Pen n(Gdiplus::Color(0xff, 0xb1, 0x3d), (float)(2 * sc)); float cx = r.left + (float)(18 * sc), cy = (r.top + r.bottom) / 2.f, k = (float)sc; g.DrawLine(&n, cx - 5 * k, cy, cx - 1.5f * k, cy + 3.5f * k); g.DrawLine(&n, cx - 1.5f * k, cy + 3.5f * k, cx + 5 * k, cy - 4 * k); }
}

static void selectGpu(int i) { if (test.g || test.m) stopAll(L"Stopped because another card was chosen", false); cfg.gpu = i; linkSeen.reset(); g_sensors.select(i); for (auto& h : hist) h.clear(); histNext = 0; rd = Readings(); test.used = false; test.gRan = test.mRan = false; test.stop.clear(); applyScene(); captions(); saveConfig(); if (gpu()) addLog(gpu()->name + L" chosen"); if (gpu() && !gpu()->clDevice) addLog(L"This card can't be tested. Install its driver from the maker's site, then start again.", C_GOLD); }
static void placeDefault() { RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0); SetWindowPos(wnd, nullptr, wa.left + 40, wa.top + 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); fitWindow(); RECT r = visibleRect(wnd), s, v; GetWindowRect(scn, &s); v = visibleRect(scn); SetWindowPos(scn, nullptr, r.right - (v.left - s.left), r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); fitScene(); }
enum { LIST_PICKED = 0x7001 };
static bool listPicked(int id, int code) {
    if (code == CBN_CLOSEUP || (code == CBN_SELCHANGE && !SendMessageW(ctl(id), CB_GETDROPPEDSTATE, 0, 0))) PostMessageW(wnd, WM_COMMAND, MAKEWPARAM(id, LIST_PICKED), 0);
    return code == LIST_PICKED;
}
static void onCommand(int id, int code) {
    auto n = [&](int c) { wchar_t t[16]; GetWindowTextW(ctl(c), t, 16); return min(100000, _wtoi(t)); };
    if (id >= M_METHOD && id < M_METHOD + LOAD_COUNT) { setMethod(id - M_METHOD); return; }
    if (id >= M_HAIR && id < M_HAIR + 4) { int k = id - M_HAIR; if (k != P().hair) { edited([&](Preset& p) { p.hair = k; }, showCustom && customSize()); applyScene(); addLog(std::wstring(L"Hair amount: ") + HAIR[k]); } return; }
    switch (id) {
    // a list is acted on once it is closed, so arrow keys can walk through it without starting anything
    case ID_GPU: if (listPicked(id, code)) { int i = (int)SendMessageW(ctl(id), CB_GETCURSEL, 0, 0); if (i >= 0 && i != cfg.gpu) selectGpu(i); } break;
    case ID_BURN: toggleGpu(); break; case ID_MEM: toggleMem(); break; case ID_TOGGLE: show3d(!cfg.show3d); break;
    case ID_SIZE: if (listPicked(id, code)) { int i = (int)SendMessageW(ctl(ID_SIZE), CB_GETCURSEL, 0, 0); if (i < 0 || (i == NSIZES && showCustom) || (i < NSIZES && !showCustom && SIZES[i].w == P().w && SIZES[i].h == P().h)) break; if (i < NSIZES) setSize(SIZES[i].w, SIZES[i].h, false); else { edited([](Preset&) {}, true); SetFocus(ctl(ID_CW)); } } break;
    case ID_CW: case ID_CH: if (code == EN_KILLFOCUS && !filling && showCustom) { int w = max(64, min(16384, n(ID_CW))), h = max(64, min(16384, n(ID_CH))); if (w != P().w || h != P().h) setSize(w, h, true); else { putNum(ID_CW, w); putNum(ID_CH, h); } } break;
    case ID_CORE: case ID_HOT: case ID_VRAM: case ID_MIN: if (code == EN_CHANGE && !filling) { int v = id == ID_MIN ? n(id) : min(150, n(id)); int& c = id == ID_CORE ? P().core : id == ID_HOT ? P().hot : id == ID_VRAM ? P().vram : P().minutes; if (v != c) limitTyped = GetTickCount64(), edited([&](Preset& p) { (id == ID_CORE ? p.core : id == ID_HOT ? p.hot : id == ID_VRAM ? p.vram : p.minutes) = v; }, showCustom && customSize()); } else if (code == EN_KILLFOCUS) { filling = true; for (auto& q : { std::make_pair(ID_CORE, P().core), std::make_pair(ID_HOT, P().hot), std::make_pair(ID_VRAM, P().vram), std::make_pair(ID_MIN, P().minutes) }) putNum(q.first, q.second); filling = false; } break;
    case ID_PRESET: if (listPicked(id, code)) { int i = (int)SendMessageW(ctl(id), CB_GETCURSEL, 0, 0); if (i < 0 || i == curPreset) break; curPreset = i; showPreset(false); applyScene(); fitScene(); saveConfig(); } break;
    case ID_SAVEAS: savePresetAs(); break; case ID_DEFAULT: cfg.def = P().name; fillPresets(); saveConfig(); break;
    case ID_EXPORT: if (test.used) { SYSTEMTIME t; GetLocalTime(&t); std::wstring p = pickFile(true, L"JPEG image\0*.jpg\0", fmt(L"nwr_result_%04d%02d%02d_%02d%02d.jpg", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute), L"jpg"); if (!p.empty() && !exportJpeg(p)) message(L"Not saved", L"The image could not be written there. Choose another folder.", 420, 170); } break;
    case M_LOADCFG: { std::wstring p = pickFile(false, L"Config file (*.ini)\0*.ini\0All files\0*.*\0", L"", L"ini"); if (p.empty()) break; int g = cfg.gpu; if (!loadConfig(p)) { message(L"Not loaded", L"This file has no NWR GPU Tester presets in it.", 420, 170); break; } cfg.gpu = g; fixConfig(); g_sensors.connectorType = cfg.connector; showPreset(false); SetWindowPos(wnd, cfg.top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); show3d(cfg.show3d); fitScene(); break; }
    case M_FOLDER: saveConfig(); ShellExecuteW(wnd, L"open", L"explorer.exe", (L"/select,\"" + iniPath() + L"\"").c_str(), nullptr, SW_SHOW); break;
    case M_LOG: case ID_LOGSW: if (cfg.log) fileEvent(L"Log stopped", false), flushLog(); cfg.log = !cfg.log; nextLog = 0; logErr.clear(); if (cfg.log) logOpen(); else logWait.clear(); addLog(cfg.log ? L"Writing readings to " + cfg.logFile : L"Stopped writing the log file"); InvalidateRect(ctl(ID_LOGSW), nullptr, FALSE); saveConfig(); break;
    case M_LOGFILE: { std::wstring p = pickFile(true, L"Log file (*.log)\0*.log\0", cfg.logFile, L"log"); if (!p.empty()) { cfg.logFile = p; logErr.clear(); if (cfg.log) logOpen(); saveConfig(); } break; }
    case M_EXIT: PostMessageW(wnd, WM_CLOSE, 0, 0); break;
    case M_COPY: if (OpenClipboard(wnd)) { std::wstring t = readingsText(); EmptyClipboard(); HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (t.size() + 1) * 2); memcpy(GlobalLock(g), t.c_str(), (t.size() + 1) * 2); GlobalUnlock(g); SetClipboardData(CF_UNICODETEXT, g); CloseClipboard(); } break;
    case M_RESETLIM: { bool s = gpu() && gpu()->server; edited([&](Preset& p) { p.core = s ? 82 : 84; p.hot = s ? 0 : 100; p.vram = s ? 95 : 100; }, showCustom && customSize()); break; }
    case M_DELPRESET: { if (P().name == CUSTOM || cfg.presets.size() < 3) break; bool d = P().name == cfg.def; cfg.presets.erase(cfg.presets.begin() + curPreset); if (d) cfg.def = cfg.presets[0].name; curPreset = findPreset(cfg.def); showPreset(false); applyScene(); fitScene(); saveConfig(); break; }
    case M_SETTINGS: settings(); break; case M_FULL: if (!cfg.show3d) show3d(true); setFull(!fullScreen); break; case M_HEAT: cfg.heatFx = !cfg.heatFx; saveConfig(); break; case M_SNAP: cfg.snap = !cfg.snap; saveConfig(); break;
    case M_TOP: cfg.top = !cfg.top; for (HWND h : { scn, wnd }) SetWindowPos(h, cfg.top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); saveConfig(); break;
    case M_GRAPHS: cfg.graphs = !cfg.graphs; saveConfig(); break; case M_PCIE: pcieOpen(); break; case M_RESETWIN: setFull(false); if (!cfg.show3d) show3d(true); placeDefault(); rememberPlaces(); saveConfig(); break;
    case M_HELP: message(L"What the readings mean", HELP_READ, 600, 520); break; case M_CAPHELP: message(L"PerfCap reasons explained", HELP_CAP, 560, 540); break; case M_CARDHELP: message(L"What this card can report", cardHelp(), 560, 520); break;
    case M_HOTTEST: hotTest(); break;
    case M_REPORT: { std::wstring p = pickFile(true, L"Text file\0*.txt\0", L"nwr_sensor_report.txt", L"txt"); if (!p.empty()) saveTextFile(p, g_sensors.rawReport(cfg.gpu) + L"\r\n" + readingsText()); break; }
    case M_ABOUT: about(); break;
    }
    InvalidateRect(wnd, nullptr, FALSE);
}

// ----------------------------------------------------------------- main window
// Puts what the engines report, new errors and a short reading into the log.
static void watchLink() {                                              // new PCIe errors go into the log file. In the window the row turns red.
    static std::vector<unsigned long long> old; auto t = linkTotal(rd.linkErrors); if (!t) return;
    auto keep = [&] { linkSeen = t; old.clear(); for (auto& c : rd.linkErrors) old.push_back(c.now.value_or(0)); };
    if (!linkSeen || *t < *linkSeen || old.size() != rd.linkErrors.size()) { keep(); return; }
    if (*t <= *linkSeen || nowSec() < linkNext) return;
    std::wstring which; int more = 0; for (size_t i = 0; i < old.size(); i++) { auto& c = rd.linkErrors[i]; if (!c.error || !c.now || *c.now <= old[i]) continue; if (more++ < 4) which += (which.empty() ? L" (" : L", ") + c.name + L" +" + num((double)(*c.now - old[i])); }
    if (more > 4) which += fmt(L" and %d more", more - 4); if (!which.empty()) which += L")";
    unsigned long long d = *t - *linkSeen; fileEvent(num((double)d) + (d == 1 ? L" new PCIe error, " : L" new PCIe errors, ") + num((double)*t) + L" in total" + which, true); keep(); linkNext = nowSec() + 5;
}
static void watchLog() {
    static std::wstring hotTold; if (!rd.hotNote.empty() && rd.hotNote != hotTold) addLog(rd.hotNote, C_GOLD); hotTold = rd.hotNote;
    static double told = 0; if (rd.driverCore && !told) { told = rd.driverCore; addLog(fmt(L"The NVIDIA driver says the GPU is at %.0f°, but its own sensor says %.0f°. Using the sensor. A restart or a newer driver usually fixes this.", rd.driverCore, rd.core.value_or(0)), C_GOLD); }
    static std::wstring gn, mn; static uint64_t ge = 0, me = 0; static double next = 0, nextMem = 0, nextE = 0, nextM = 0; double n = nowSec(); if (!test.g) { gn.clear(); ge = 0; } if (!test.m) { mn.clear(); me = 0; nextMem = 0; } if (!test.g && !test.m) { next = n + 10; return; }
    if (test.g && g_burn.fresh) { for (auto& q : g_burn.takeEvents()) addLog(q); std::wstring t = g_burn.getNote(); if (t != gn && !t.empty()) addLog(t); gn = t; uint64_t e = test.gErr + test.sErr; if (e > ge && n >= nextE) { addLog(gpuErr(), C_RED); ge = e; nextE = n + 5; } }
    if (test.m && g_mem.fresh) { std::wstring t = g_mem.getNote(); if (t != mn && n >= nextMem && !t.empty()) { addLog(t); mn = t; nextMem = n + (test.mErr ? 5 : 20); } if (test.mErr > me && n >= nextM) { addLog(errText(test.mErr, L"memory"), C_RED); me = test.mErr; nextM = n + 5; } }
    if (n >= next) { next = n + 10; std::wstring t; auto a = [&](const wchar_t* k, const Val& v, const wchar_t* u) { if (v) t += (t.empty() ? L"" : L", ") + std::wstring(k) + num(*v) + u; }; a(L"GPU ", rd.core, L"°"); a(L"mem ", rd.vram, L"°"); a(L"", rd.totalWatts, L" W"); if (!t.empty()) addLog(t, C_MUTED); }
}
// The 3D scene shows how hot the card is and how fast its fans turn
static void feedScene() {
    double hottest = rd.hot ? *rd.hot : rd.core.value_or(0),    // cards without a hot spot sensor use the core
         core = rd.core ? *rd.core : rd.hot ? *rd.hot - 12 : 0, rpm[3] = {};
    if (!rd.fans.empty()) for (int i = 0; i < 3; i++) { auto& f = rd.fans[min((size_t)i, rd.fans.size() - 1)]; rpm[i] = f.rpm ? *f.rpm : f.percent.value_or(0) * 30; }
    sceneReadings(cfg.heatFx ? core : 0, cfg.heatFx ? hottest : 0, cfg.heatFx ? rd.vram.value_or(rd.when > 0 ? -1 : 0) : 0, rpm);
}
static void tick() {
    if (testOption(L"NWR_TEST_BEAT")) { static double was = 0; double n = nowSec(); if (was && n - was > 1.2) addLog(fmt(L"WINDOW STOOD STILL %.1f s", n - was)); was = n; }
    Readings r = g_sensors.get(); size_t hh = (size_t)readingsHeight(rd); bool fresh = r.when != rd.when; rd = r; if (hh != (size_t)readingsHeight(rd)) fitWindow();
    feedScene(); double n = nowSec(); bool run = test.g || test.m;
    if (fresh && n >= histNext && (run || !test.used)) { histNext = n + histStep; for (int i = 0; i < 3; i++) { Val v = tempOf(r, i); hist[i].push_back(v ? (float)*v : hist[i].empty() ? 0 : hist[i].back()); } if (hist[0].size() >= 600) { if (run) { histStep *= 2; for (auto& h : hist) { for (size_t k = 0; k < h.size() / 2; k++) h[k] = max(h[2 * k], h[2 * k + 1]); h.resize(h.size() / 2); } } else for (auto& h : hist) h.erase(h.begin()); } }
    if (run) {
        counts(); test.last = r; for (int i = 0; i < 3; i++) { Val v = tempOf(r, i); if (v && *v > test.maxT[i].value_or(0)) test.maxT[i] = v; } if (r.totalWatts) { if (*r.totalWatts > test.maxW.value_or(0)) test.maxW = r.totalWatts; if (fresh) { test.sumW += *r.totalWatts; test.nW++; } } if (r.coreClock && *r.coreClock > test.maxClk.value_or(0)) test.maxClk = r.coreClock;
        int L[3] = { P().core, P().hot, P().vram }; std::wstring why; bool bad = false, typing = GetTickCount64() - limitTyped < 3000; for (int i = 0; i < 3 && !typing; i++) { Val v = tempOf(r, i); if (L[i] && v && *v >= L[i]) { why = fmt(L"Stopped: %s reached %.0f °C", TNAME[i], *v); break; } }
        if (why.empty() && !typing && P().minutes) { double t = max(test.g ? n - test.g0 : 0, test.m ? n - test.m0 : 0); if (t >= P().minutes * 60.0) why = fmt(L"Finished after %d %s", P().minutes, P().minutes == 1 ? L"minute" : L"minutes"); }
        if (why.empty() && n - r.when > 15) { why = L"Stopped: the card's sensors stopped answering"; bad = true; }
        if (why.empty() && test.g && g_burn.fresh && !g_burn.running) { why = g_burn.getFailure(); bad = true; } if (why.empty() && test.m && g_mem.fresh && !g_mem.running) { why = g_mem.getFailure(); bad = true; }
        if (why.empty() && test.g && cfg.show3d) { std::wstring f = sceneFailure(); if (f.find(L"stopped or reset") != std::wstring::npos) { why = f; bad = true; } }
        g_scenePreparing = gpuPhase() == 1; watchLog(); if (!why.empty()) stopAll(why, bad); InvalidateRect(ctl(ID_BURN), nullptr, FALSE); InvalidateRect(ctl(ID_MEM), nullptr, FALSE);
    }
    if (!run) watchLog(); watchLink(); writeLog(); sceneTitle(); InvalidateRect(wnd, nullptr, FALSE); if (pcieWnd) InvalidateRect(pcieWnd, nullptr, FALSE);
}
static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); if (h == wnd) paintMain(dc); EndPaint(h, &ps); return 0; }
    case WM_TIMER: tick(); return 0;
    case WM_HOTDONE: { auto* r = (std::wstring*)l; hotBusy = false; addLog(L"Hot spot test: " + *r, w ? C_GOLD : C_RED); addLog(L"Saved in nwr_hotspot_test.txt beside the program"); delete r; return 0; }
    case WM_COMMAND: onCommand(LOWORD(w), HIWORD(w)); return 0;
    case WM_DRAWITEM: { auto* d = (DRAWITEMSTRUCT*)l; if (d->CtlType == ODT_MENU) drawMenu(d); else if (!drawListItem(d)) drawButton(d, fonts, sc); return TRUE; }
    case WM_MEASUREITEM: { auto* d = (MEASUREITEMSTRUCT*)l; if (d->CtlType == ODT_MENU) measureMenu(d); else d->itemHeight = X(28); return TRUE; }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: SetTextColor((HDC)w, C_TEXT); SetBkColor((HDC)w, C_BAR); return (LRESULT)brField;
    case WM_LBUTTONDOWN: { POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; SetFocus(h); HDC dc = GetDC(h); int hit = -1; for (int i = 0; i < 5; i++) { RECT r = menuRect(dc, i); if (PtInRect(&r, p)) hit = i; } ReleaseDC(h, dc); if (hit >= 0) openMenu(hit); else if (PtInRect(&pcieHit, p)) pcieOpen(); return 0; }
    case WM_MOUSEMOVE: { POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; bool on = PtInRect(&pcieHit, p); if (on != pcieHover) { pcieHover = on; InvalidateRect(h, &pcieHit, FALSE); } if (on) { TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t); } break; }
    case WM_MOUSELEAVE: if (pcieHover) { pcieHover = false; InvalidateRect(h, &pcieHit, FALSE); } return 0;
    case WM_SETCURSOR: if ((HWND)w == h && LOWORD(l) == HTCLIENT && pcieHover) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; } break;
    case WM_SYSCHAR: { const wchar_t* k = L"fevsh"; const wchar_t* q = wcschr(k, towlower((wchar_t)w)); if (w && q) { openMenu((int)(q - k)); return 0; } break; }
    case WM_ENTERSIZEMOVE: moveStart(h); return 0; case WM_MOVING: snapMove(h, (RECT*)l); return TRUE; case WM_EXITSIZEMOVE: grabbed = false; rememberPlaces(); saveConfig(); return 0;
    case WM_DPICHANGED: { RECT* r = (RECT*)l; SetWindowPos(h, nullptr, r->left, r->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); fitWindow(); return 0; }
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: if (h != wnd) break; KillTimer(h, 1); hotStop = true; if (hotThread.joinable()) hotThread.join(); rememberPlaces(); saveConfig(); sceneStress(false); burnStop(); memStop(); sceneStop(); burnEnd(); memEnd(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    inst = hi; timeBeginPeriod(1); INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_STANDARD_CLASSES }; InitCommonControlsEx(&ic); Gdiplus::GdiplusStartupInput gi; ULONG_PTR gt; Gdiplus::GdiplusStartup(&gt, &gi, nullptr); loadFonts(); brBg = CreateSolidBrush(C_BG); brField = CreateSolidBrush(C_BAR);
    loadConfig(iniPath()); fixConfig(); g_sensors.connectorType = cfg.connector; g_sensors.init(); if (cfg.gpu >= (int)g_sensors.gpus.size()) cfg.gpu = 0; g_sensors.select(cfg.gpu); g_sensors.start(); rd = g_sensors.get();
    WNDCLASSEXW wc = { sizeof wc }; wc.hInstance = hi; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hIcon = wc.hIconSm = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APP)); wc.lpfnWndProc = wndProc; wc.lpszClassName = L"NwrMain"; RegisterClassExW(&wc); wc.lpfnWndProc = scnProc; wc.style = CS_DBLCLKS; wc.lpszClassName = L"NwrScene"; RegisterClassExW(&wc); wc.style = 0; wc.lpfnWndProc = pcieProc; wc.lpszClassName = L"NwrPcie"; RegisterClassExW(&wc); wc.lpfnWndProc = dlgProc; wc.hbrBackground = brBg; wc.lpszClassName = L"NwrDialog"; RegisterClassExW(&wc);
    HWND h = CreateWindowExW(0, L"NwrMain", softwareTestMode() ? L"NWR GPU Tester (testing on the processor)" : L"NWR GPU Tester", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, 40, 20, 900, 840, nullptr, nullptr, hi, nullptr);
    scn = CreateWindowExW(0, L"NwrScene", L"3D scene", WS_OVERLAPPEDWINDOW, 960, 20, 800, 480, nullptr, nullptr, hi, nullptr); wnd = h; darkFrame(h); darkFrame(scn);
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD s, int id) { return CreateWindowExW(0, c, t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | s, 0, 0, 10, 10, h, (HMENU)(INT_PTR)id, hi, nullptr); }; const DWORD CS = CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL;
    newCombo(mk(L"COMBOBOX", L"Graphics card", CS, ID_GPU)); mk(L"BUTTON", L"Stress GPU", BS_OWNERDRAW, ID_BURN); mk(L"BUTTON", L"Stress memory", BS_OWNERDRAW, ID_MEM); newCombo(mk(L"COMBOBOX", L"3D size", CS, ID_SIZE)); mk(L"BUTTON", L"", BS_OWNERDRAW, ID_TOGGLE); for (int i : { ID_CW, ID_CH }) { HWND e = mk(L"EDIT", L"", ES_NUMBER, i); SendMessageW(e, EM_LIMITTEXT, 5, 0); SetWindowSubclass(e, editProc, 1, 0); }
    newCombo(mk(L"COMBOBOX", L"Preset", CS, ID_PRESET)); mk(L"BUTTON", L"Save as…", BS_OWNERDRAW, ID_SAVEAS); mk(L"BUTTON", L"", BS_OWNERDRAW, ID_DEFAULT); for (int i : { ID_CORE, ID_HOT, ID_VRAM, ID_MIN }) { HWND e = mk(L"EDIT", L"", ES_NUMBER, i); SendMessageW(e, EM_LIMITTEXT, i == ID_MIN ? 6 : 3, 0); SetWindowSubclass(e, editProc, 1, 0); } mk(L"BUTTON", L"Export JPEG", BS_OWNERDRAW, ID_EXPORT); mk(L"BUTTON", L"Write to log", BS_OWNERDRAW, ID_LOGSW);
    LoadLibraryW(L"msftedit.dll"); { HWND e = mk(L"RICHEDIT50W", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, ID_LOG); if (e) { SendMessageW(e, EM_SETBKGNDCOLOR, 0, C_BAR); SetWindowSubclass(e, logProc, 1, 0); auto th = (HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR))(void*)GetProcAddress(LoadLibraryW(L"uxtheme.dll"), "SetWindowTheme"); if (th) th(e, L"DarkMode_Explorer", nullptr); } }
    for (auto& g : g_sensors.gpus) SendMessageW(ctl(ID_GPU), CB_ADDSTRING, 0, (LPARAM)(g.name + (g.vram >= 1u << 29 ? fmt(L" (%.0f GB%s)", g.vram / 1073741824.0, g.server ? L", no display output" : L"") : L"")).c_str()); if (g_sensors.gpus.empty()) SendMessageW(ctl(ID_GPU), CB_ADDSTRING, 0, (LPARAM)L"No graphics card found"); SendMessageW(ctl(ID_GPU), CB_SETCURSEL, g_sensors.gpus.empty() ? 0 : cfg.gpu, 0);
    for (auto& s : SIZES) SendMessageW(ctl(ID_SIZE), CB_ADDSTRING, 0, (LPARAM)(fmt(L"%d × %d", s.w, s.h) + s.extra).c_str()); SendMessageW(ctl(ID_SIZE), CB_ADDSTRING, 0, (LPARAM)L"Custom size…");
    bool placed = cfg.x != INT_MIN && cfg.sx != INT_MIN; auto visible = [](int x, int y) { return MonitorFromPoint({ x + 60, y + 10 }, MONITOR_DEFAULTTONULL) != nullptr; };
    showPreset(false); if (placed && visible(cfg.x, cfg.y)) SetWindowPos(h, nullptr, cfg.x, cfg.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER); fitWindow(); if (placed && visible(cfg.sx, cfg.sy)) { SetWindowPos(scn, nullptr, cfg.sx, cfg.sy, 0, 0, SWP_NOSIZE | SWP_NOZORDER); fitScene(); } else placeDefault();
    if (cfg.top) for (HWND q : { scn, h }) SetWindowPos(q, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    { RECT r; GetClientRect(scn, &r); sceneWindowSize(r.right, r.bottom); } sceneStart(scn); show3d(cfg.show3d); captions(); if (cfg.log) logOpen(); addLog(gpu() ? gpu()->name + L" ready" : L"No graphics card was found", gpu() ? C_TEXT : C_GOLD); if (gpu() && !gpu()->clDevice) addLog(L"This card can't be tested. Install its driver from the maker's site, then start again.", C_GOLD); if (cfg.log) addLog(L"Writing readings to " + cfg.logFile);
    ShowWindow(h, show); SetFocus(ctl(ID_BURN)); SetTimer(h, 1, 500, nullptr);
    ACCEL a[] = { { FCONTROL | FVIRTKEY, 'S', ID_SAVEAS }, { FCONTROL | FVIRTKEY, 'O', M_LOADCFG }, { FCONTROL | FVIRTKEY, 'L', M_LOG }, { FCONTROL | FVIRTKEY, 'E', ID_EXPORT }, { FCONTROL | FVIRTKEY, VK_OEM_COMMA, M_SETTINGS }, { FVIRTKEY, VK_F2, ID_TOGGLE }, { FVIRTKEY, VK_F11, M_FULL }, { FVIRTKEY, VK_F1, M_HELP } }; HACCEL ac = CreateAcceleratorTableW(a, sizeof a / sizeof *a); MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        bool ours = m.hwnd == h || m.hwnd == scn || IsChild(h, m.hwnd); if (m.message == WM_KEYDOWN && m.wParam == 'C' && GetKeyState(VK_CONTROL) < 0 && ours) { wchar_t c[16]; GetClassNameW(m.hwnd, c, 16); if (_wcsicmp(c, L"Edit") && _wcsicmp(c, L"RICHEDIT50W")) { onCommand(M_COPY, 0); continue; } }
        if (ours && TranslateAcceleratorW(h, ac, &m)) continue; if (m.message != WM_SYSCHAR && IsDialogMessageW(h, &m)) continue; if (m.message == WM_SYSCHAR && IsChild(h, m.hwnd)) { SendMessageW(h, WM_SYSCHAR, m.wParam, m.lParam); continue; } TranslateMessage(&m); DispatchMessageW(&m);
    }
    g_sensors.stop(); timeEndPeriod(1); return 0;
}
