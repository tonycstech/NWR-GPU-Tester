// NWR GPU Tester - the 3D window. Draws a looping scene with Direct3D 11. Under
// load every frame is drawn twice and the two copies are compared on the card, so
// a wrong pixel is counted and its square is outlined in bright pink.
#include "common.h"
#include "resource.h"
#include <d3d11.h>
#include <dxgi1_5.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

std::atomic<uint64_t> g_sceneErrors{ 0 }, g_sceneFrames{ 0 }, g_scenePixels{ 0 };
std::atomic<int> g_sceneFps10{ 0 };
std::atomic<int> g_sceneShape{ 0 }, g_sceneIdle{ -1 }, g_sceneCpu{ 0 };
std::atomic<bool> g_sceneFull{ false }, g_scenePreparing{ false };
std::atomic<bool> g_sceneOnly{ false }, g_sceneBusy{ false };

template <class T> struct P {                       // small COM pointer
    T* p = nullptr; P() {} P(const P&) = delete; ~P() { reset(); }
    void reset() { if (p) p->Release(); p = nullptr; }
    T** operator&() { reset(); return &p; } T* operator->() const { return p; } operator T*() const { return p; }
};

static struct {
    std::mutex mx; Gpu gpu; int w = 1280, h = 720, gen = 0; bool have = false;
    HWND wnd = nullptr; std::thread th; std::atomic<bool> counted{ false }, quit{ false }, shown{ false }, stress{ false }, own{ true };
    std::atomic<int> cw{ 640 }, ch{ 360 }; std::wstring failure, title; std::atomic<uint32_t> badUntil[TILES];
} S;

static void setFail(const std::wstring& s) { std::lock_guard<std::mutex> l(S.mx); S.failure = s; }
std::wstring sceneFailure() { std::lock_guard<std::mutex> l(S.mx); return S.failure; }
void sceneConfigure(const Gpu& g, int w, int h) {
    std::lock_guard<std::mutex> l(S.mx);
    if (S.have && S.gpu.name == g.name && S.gpu.bus == g.bus && S.gpu.dev == g.dev && S.w == w && S.h == h) return;
    S.gpu = g; S.w = w; S.h = h; S.have = true; S.failure.clear(); S.gen++; for (auto& b : S.badUntil) b = 0;
}
static std::atomic<int> s_hair{ 3 };
void sceneHair(int amount) { s_hair = std::min(3, std::max(0, amount)); }
static struct { std::mutex mx; double core = 0, hottest = 0, mem = 0, rpm[3] = {}; } H;
void sceneReadings(double core, double hottest, double mem, const double rpm[3]) { std::lock_guard<std::mutex> l(H.mx); H.core = core; H.hottest = hottest; H.mem = mem; for (int i = 0; i < 3; i++) H.rpm[i] = rpm[i]; }
void sceneShow(bool on) { S.shown = on; }
void sceneStress(bool on) {
    if (on && !S.stress) { S.counted = true; g_scenePixels = 0; g_sceneErrors = 0; g_sceneFrames = 0; for (auto& b : S.badUntil) b = 0; }
    S.stress = on;
}
void sceneWindowSize(int w, int h) { S.cw = std::max(1, w); S.ch = std::max(1, h); }
bool sceneDrawsItself() { return S.own; }

struct V { float p[3], n[3], t[3], uv[2]; };
struct Mat { float m[4][4]; };
static Mat mul(const Mat& a, const Mat& b) { Mat r; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { r.m[i][j] = 0; for (int k = 0; k < 4; k++) r.m[i][j] += a.m[i][k] * b.m[k][j]; } return r; }
static Mat place(float s, float yaw, float x, float y, float z) { float c = cosf(yaw) * s, n = sinf(yaw) * s; return { { { c, 0, n, 0 }, { 0, s, 0, 0 }, { -n, 0, c, 0 }, { x, y, z, 1 } } }; }
static void norm(float* v) { float l = 1 / sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); for (int i = 0; i < 3; i++) v[i] *= l; }
static void cross(const float* a, const float* b, float* o) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
static Mat look(const float* e, const float* at) {
    float z[3] = { e[0] - at[0], e[1] - at[1], e[2] - at[2] }, up[3] = { 0, 1, 0 }, x[3], y[3]; norm(z); cross(up, z, x); norm(x); cross(z, x, y); Mat r = {};
    for (int i = 0; i < 3; i++) { r.m[i][0] = x[i]; r.m[i][1] = y[i]; r.m[i][2] = z[i]; r.m[3][0] -= e[i] * x[i]; r.m[3][1] -= e[i] * y[i]; r.m[3][2] -= e[i] * z[i]; }
    r.m[3][3] = 1; return r;
}

struct Mesh { std::vector<V> v; std::vector<uint32_t> i; UINT first = 0, base = 0; };
static void grid(Mesh& m, int a, int b) { for (int i = 0; i < a; i++) for (int j = 0; j < b; j++) { uint32_t k = i * (b + 1) + j, n = k + b + 1; for (uint32_t q : { k, n, k + 1, k + 1, n, n + 1 }) m.i.push_back(q); } }
static Mesh ring(float R, float r, int a, int b, bool standing = false) {
    Mesh m; for (int i = 0; i <= a; i++) for (int j = 0; j <= b; j++) {
        float t = 6.2831853f * i / a, q = 6.2831853f * j / b; V v = {}; float n[3] = { cosf(t) * cosf(q), sinf(q), sinf(t) * cosf(q) }, p[3] = { cosf(t) * R + n[0] * r, n[1] * r, sinf(t) * R + n[2] * r }, g[3] = { -sinf(t), 0, cosf(t) };
        if (standing) { std::swap(n[1], n[2]); std::swap(p[1], p[2]); std::swap(g[1], g[2]); } memcpy(v.n, n, 12); memcpy(v.p, p, 12); memcpy(v.t, g, 12); v.uv[0] = (float)i / a; v.uv[1] = (float)j / b; m.v.push_back(v);
    }
    grid(m, a, b); return m;
}
// ------- parts of the graphics card, 3 units long, fans towards +z
static void quad(Mesh& m, const float (*q)[3]) {
    float a[3], b[3], n[3]; for (int i = 0; i < 3; i++) { a[i] = q[1][i] - q[0][i]; b[i] = q[3][i] - q[0][i]; } if (a[0] * a[0] + a[1] * a[1] + a[2] * a[2] < 1e-12f) for (int i = 0; i < 3; i++) a[i] = q[2][i] - q[0][i]; cross(a, b, n); norm(n); norm(a); uint32_t k = (uint32_t)m.v.size();
    for (int i = 0; i < 4; i++) { V v = {}; memcpy(v.p, q[i], 12); memcpy(v.n, n, 12); memcpy(v.t, a, 12); v.uv[0] = q[i][0] * 0.3f + q[i][2] * 0.2f; v.uv[1] = q[i][1] * 0.9f + q[i][2] * 0.5f; m.v.push_back(v); } for (uint32_t q2 : { 0, 1, 2, 0, 2, 3 }) m.i.push_back(k + q2);
}
static void box(Mesh& m, float cx, float cy, float cz, float sx, float sy, float sz, float bv = 0) {          // with chamfered edges
    const float C[3] = { cx, cy, cz }, H[3] = { sx / 2, sy / 2, sz / 2 }; bv = std::min(bv, std::min(H[0], std::min(H[1], H[2])) * 0.9f);
    auto P3 = [&](int ax, float s, float u, float v, float* o) { int b = (ax + 1) % 3, c = (ax + 2) % 3; o[ax] = C[ax] + s * H[ax]; o[b] = C[b] + u * (H[b] - bv); o[c] = C[c] + v * (H[c] - bv); };
    for (int ax = 0; ax < 3; ax++) for (float s : { -1.f, 1.f }) { float q[4][3]; P3(ax, s, -1, -s, q[0]); P3(ax, s, 1, -s, q[1]); P3(ax, s, 1, s, q[2]); P3(ax, s, -1, s, q[3]); quad(m, q); }
    if (bv <= 0) return;
    for (int ax = 0; ax < 3; ax++) for (float s : { -1.f, 1.f }) for (float t : { -1.f, 1.f }) {              // the edge between side ax and side b
        int b = (ax + 1) % 3, c = (ax + 2) % 3; float q[4][3]; for (int k = 0; k < 4; k++) { float e = k == 0 || k == 3 ? -1.f : 1.f; bool on = k < 2; q[k][ax] = C[ax] + s * (on ? H[ax] : H[ax] - bv); q[k][b] = C[b] + t * (on ? H[b] - bv : H[b]); q[k][c] = C[c] + e * (H[c] - bv); } if (s * t < 0) { std::swap(q[0], q[1]); std::swap(q[2], q[3]); } quad(m, q);
    }
}
static const float FANX[3] = { -0.98f, 0, 0.98f }, HOLE = 0.445f, CH = 1.24f, CL = 3.0f;
static Mesh shroud() {
    Mesh m; const int N = 96; const float zf = 0.23f;
    for (int f = 0; f < 3; f++) {
        const float x = FANX[f], l = f == 0 ? CL / 2 - 0.98f : 0.49f, r = f == 2 ? CL / 2 - 0.98f : 0.49f, hy = CH / 2;
        for (int i = 0; i < N; i++) {
            float P[2][5][3]; for (int k = 0; k < 2; k++) { float a = 6.2831853f * (i + k) / N, c = cosf(a), n = sinf(a), e = std::min(fabsf(c) > 1e-5f ? (c > 0 ? r : l) / fabsf(c) : 9.f, fabsf(n) > 1e-5f ? hy / fabsf(n) : 9.f);
                const float rr[5] = { e, HOLE + 0.035f, HOLE + 0.012f, HOLE, HOLE }, zz[5] = { zf, zf, zf + 0.018f, zf - 0.012f, zf - 0.16f }; for (int q = 0; q < 5; q++) { P[k][q][0] = x + c * rr[q]; P[k][q][1] = n * rr[q]; P[k][q][2] = zz[q]; } }
            for (int q = 0; q < 4; q++) { float Q[4][3]; memcpy(Q[0], P[0][q], 12); memcpy(Q[1], P[1][q], 12); memcpy(Q[2], P[1][q + 1], 12); memcpy(Q[3], P[0][q + 1], 12); quad(m, Q); }
        }
    }
    for (float s : { -1.f, 1.f }) { box(m, 0, s * (CH / 2 + 0.012f), 0.155f, CL + 0.03f, 0.035f, 0.17f, 0.012f); box(m, s * (CL / 2 + 0.005f), 0, 0.06f, 0.035f, CH + 0.05f, 0.36f, 0.012f); }
    for (float x : { -0.49f, 0.49f }) for (float s : { -1.f, 1.f }) { box(m, x, s * 0.43f, 0.24f, 0.10f, 0.30f, 0.05f, 0.02f); }          // raised panels between the fans
    for (float s : { -1.f, 1.f }) { box(m, s * 1.455f, 0.40f, 0.235f, 0.05f, 0.34f, 0.04f, 0.015f); box(m, s * 1.455f, -0.40f, 0.235f, 0.05f, 0.34f, 0.04f, 0.015f); }
    return m;
}
static Mesh fins() { Mesh m; for (int i = 0; i < 88; i++) box(m, -1.44f + 2.88f * i / 87, 0, -0.045f, 0.010f, CH - 0.05f, 0.235f); for (float y : { -0.38f, -0.13f, 0.13f, 0.38f }) box(m, 0, y, -0.09f, 2.92f, 0.055f, 0.055f, 0.02f); return m; }
static Mesh board() { Mesh m; box(m, 0, -0.01f, -0.185f, 2.94f, CH - 0.04f, 0.025f); box(m, -0.52f, -0.665f, -0.185f, 1.02f, 0.13f, 0.024f); box(m, -1.18f, -0.665f, -0.185f, 0.14f, 0.13f, 0.024f); return m; }
static Mesh gold() { Mesh m; for (int i = 0; i < 34; i++) { float x = -1.01f + 0.0295f * i; box(m, x, -0.685f, -0.185f, 0.018f, 0.075f, 0.028f); } for (int i = 0; i < 4; i++) box(m, -1.225f + 0.03f * i, -0.685f, -0.185f, 0.018f, 0.075f, 0.028f); for (int i = 0; i < 6; i++) for (int k = 0; k < 2; k++) box(m, 0.66f + 0.034f * i, 0.716f, -0.12f + 0.045f * k, 0.018f, 0.006f, 0.024f); return m; }
static Mesh metal() {                                                  // slot bracket and back plate
    Mesh m; box(m, -1.545f, -0.02f, -0.01f, 0.022f, 1.42f, 0.44f, 0.005f); box(m, -1.60f, 0.70f, -0.01f, 0.13f, 0.022f, 0.44f, 0.005f); box(m, 0, 0, -0.222f, CL, CH + 0.02f, 0.022f, 0.008f); return m;
}
static Mesh dark() { Mesh m; box(m, 0.745f, 0.655f, -0.10f, 0.25f, 0.115f, 0.12f, 0.012f); for (int i = 0; i < 4; i++) box(m, -1.558f, -0.42f + 0.25f * i, 0.0f, 0.012f, 0.17f, 0.075f, 0.004f); return m; }
static Mesh led() { Mesh m; for (float s : { -1.f, 1.f }) for (float x : { -0.49f, 0.49f }) box(m, x, s * 0.43f, 0.262f, 0.018f, 0.22f, 0.014f, 0.004f); box(m, 0, CH / 2 + 0.026f, 0.16f, 1.5f, 0.012f, 0.02f, 0.004f); return m; }
static Mesh blades() {
    Mesh m; const int B = 9, U = 14, W = 8;
    for (int b = 0; b < B; b++) { uint32_t k = (uint32_t)m.v.size();
        for (int i = 0; i <= U; i++) for (int j = 0; j <= W; j++) { auto pt = [&](float u, float w, float* o) { float r = 0.125f + 0.295f * u, a = 6.2831853f * b / B + 0.55f * powf(u, 1.3f) + (w - 0.5f) * (0.60f - 0.06f * u); o[0] = r * cosf(a); o[1] = r * sinf(a); o[2] = (0.5f - w) * (0.105f - 0.03f * u) - 0.02f * (w - 0.5f) * (w - 0.5f) * 4; };
            float u = (float)i / U, w = (float)j / W, p[3], a[3], c[3]; V v = {}; pt(u, w, p); pt(u + 0.01f, w, a); pt(u, w + 0.01f, c); for (int q = 0; q < 3; q++) { a[q] -= p[q]; c[q] -= p[q]; } cross(a, c, v.n); norm(v.n); norm(a); memcpy(v.p, p, 12); memcpy(v.t, a, 12); v.uv[0] = u * 0.2f; v.uv[1] = w; m.v.push_back(v); }
        for (int i = 0; i < U; i++) for (int j = 0; j < W; j++) { uint32_t q = k + i * (W + 1) + j, n = q + W + 1; for (uint32_t z : { q, n, q + 1, q + 1, n, n + 1 }) m.i.push_back(z); } }
    Mesh r = ring(0.425f, 0.010f, 96, 8, true); uint32_t k = (uint32_t)m.v.size(); m.v.insert(m.v.end(), r.v.begin(), r.v.end()); for (uint32_t i : r.i) m.i.push_back(i + k); return m;
}
static Mesh hub() { Mesh m; const int A = 48; const float pr[7][4] = { { 0, 0.060f, 0, 1 }, { 0.075f, 0.060f, 0, 1 }, { 0.115f, 0.052f, 0.4f, 0.9f }, { 0.136f, 0.034f, 0.8f, 0.6f }, { 0.143f, 0.010f, 1, 0 }, { 0.143f, -0.06f, 1, 0 }, { 0.10f, -0.07f, 0, -1 } }; for (int i = 0; i <= A; i++) for (int j = 0; j < 7; j++) { float a = 6.2831853f * i / A; V v = {}; v.p[0] = pr[j][0] * cosf(a); v.p[1] = pr[j][0] * sinf(a); v.p[2] = pr[j][1]; v.n[0] = pr[j][2] * cosf(a); v.n[1] = pr[j][2] * sinf(a); v.n[2] = pr[j][3]; norm(v.n); v.t[0] = -sinf(a); v.t[1] = cosf(a); v.uv[0] = (float)i / A * 0.1f; v.uv[1] = j / 6.f; m.v.push_back(v); } grid(m, A, 6); return m; }
// A flat block with round edges. uv = where on the front, in the same units both ways.
static Mesh block(float X, float Y, float Z, float R, int N = 16) {
    Mesh m; const float H[3] = { X, Y, Z }; for (int f = 0; f < 6; f++) { int a = f / 2, b = (a + 1) % 3, c = (a + 2) % 3; uint32_t o = (uint32_t)m.v.size();
        for (int i = 0; i <= N; i++) for (int j = 0; j <= N; j++) { auto at = [&](int k, float h) { float e = R / h * 0.999f; int q = 3; return k < q ? -1 + e * k / q : k > N - q ? 1 - e * (N - k) / q : -1 + e + (2 - 2 * e) * (k - q) / (N - 2 * q); };
            float p[3]; p[a] = f & 1 ? H[a] : -H[a]; p[b] = at(i, H[b]) * H[b]; p[c] = at(j, H[c]) * H[c]; V v = {}; float in[3]; for (int k = 0; k < 3; k++) { in[k] = std::max(-(H[k] - R), std::min(H[k] - R, p[k])); v.n[k] = p[k] - in[k]; } norm(v.n); for (int k = 0; k < 3; k++) v.p[k] = in[k] + v.n[k] * R; v.t[0] = 1; v.uv[0] = v.p[0]; v.uv[1] = v.p[1]; m.v.push_back(v); }
        for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) { uint32_t k = o + i * (N + 1) + j, n = k + N + 1; for (uint32_t q : { k, n, k + 1, k + 1, n, n + 1 }) m.i.push_back(q); } }
    return m;
}
static Mesh sphere(int a, int b) {
    Mesh m; for (int i = 0; i <= a; i++) for (int j = 0; j <= b; j++) {
        float u = 6.2831853f * i / a, w = 3.1415927f * j / b; V v = {}; v.n[0] = cosf(u) * sinf(w); v.n[1] = cosf(w); v.n[2] = sinf(u) * sinf(w); memcpy(v.p, v.n, 12);
        v.t[0] = -sinf(u); v.t[2] = cosf(u); v.uv[0] = (float)i / a; v.uv[1] = (float)j / b; m.v.push_back(v);
    }
    grid(m, a, b); return m;
}

// The bad pixel counter in the corner of the 3D window
static int dpiOfScene() { static auto f = (UINT(WINAPI*)(HWND))(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"); UINT d = f ? f(S.wnd) : 0; return d ? (int)d : 96; }
static HFONT labelFont(int dpi, bool big) { static thread_local HFONT f[2] = {}; static thread_local int d = 0; if (d != dpi) { for (auto& q : f) { if (q) DeleteObject(q); q = nullptr; } d = dpi; } HFONT& q = f[big]; if (!q) q = CreateFontW(-MulDiv(big ? 20 : 13, dpi, 96), 0, 0, 0, big ? 600 : 500, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, big ? L"Barlow SemiBold" : L"Barlow Medium"); return q; }
static std::wstring grouped(uint64_t v) { std::wstring s = std::to_wstring(v); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, L","); return s; }
static void labelText(std::wstring& a, std::wstring& b) { if (!S.counted) { a = L"Bad pixels: not checked yet"; b = L"Press Stress GPU to start counting"; return; } a = L"Bad pixels: " + grouped(g_scenePixels); b = grouped(g_sceneFrames) + (g_sceneFrames == 1 ? L" frame checked" : L" frames checked"); if (g_scenePreparing) b = L"Preparing the test…"; }
static SIZE labelSize(HDC dc, int dpi) {
    std::wstring a, b; labelText(a, b); SIZE p, q; HGDIOBJ o = SelectObject(dc, labelFont(dpi, true)); GetTextExtentPoint32W(dc, a.c_str(), (int)a.size(), &p); SelectObject(dc, labelFont(dpi, false)); GetTextExtentPoint32W(dc, b.c_str(), (int)b.size(), &q); SelectObject(dc, o);
    int step = MulDiv(24, dpi, 96), w = std::max(p.cx, q.cx) + MulDiv(20, dpi, 96); return { (w + step - 1) / step * step, p.cy + q.cy + MulDiv(10, dpi, 96) };
}
static void drawLabel(HDC dc, RECT r, int dpi) {
    std::wstring a, b; labelText(a, b); bool bad = g_scenePixels > 0; HBRUSH k = CreateSolidBrush(RGB(0x12, 0x11, 0x0f)); FillRect(dc, &r, k); DeleteObject(k); SetBkMode(dc, TRANSPARENT);
    RECT t = r; t.left += MulDiv(10, dpi, 96); t.top += MulDiv(4, dpi, 96); HGDIOBJ o = SelectObject(dc, labelFont(dpi, true)); SetTextColor(dc, bad ? RGB(0xff, 0x6b, 0x57) : RGB(0xf2, 0xee, 0xe6)); int h = DrawTextW(dc, a.c_str(), -1, &t, DT_SINGLELINE | DT_NOPREFIX);
    t.top += h; SelectObject(dc, labelFont(dpi, false)); SetTextColor(dc, RGB(0xb8, 0xb2, 0xa6)); DrawTextW(dc, b.c_str(), -1, &t, DT_SINGLELINE | DT_NOPREFIX); SelectObject(dc, o);
}

struct CB { Mat vp, world, lightVp; float eye[4], color[4], par[4], par2[4], heat[4], spotB[4], spot[4], camX[4], camY[4], camZ[4]; };
struct Tex { P<ID3D11Texture2D> t; P<ID3D11RenderTargetView> r; P<ID3D11ShaderResourceView> s; int w = 0, h = 0; };

class Renderer {
public:
    struct Fx { float hair = 1, warm = 0, red = 0, fire = 0, cold = 0, flame = 0, haze = 0, shake = 0, fan[3] = {}; struct { float mix = 1, none = 0; int face = 0, before = 0; } look[2]; } fx;       // look: 0 = GPU, 1 = memory       // what the temperatures and fans do to the picture
    std::wstring err; int w, h; bool window = false;
    bool open(const Gpu& g, int W_, int H_, HWND wnd) {
        w = W_; h = H_; P<IDXGIFactory2> f; P<IDXGIAdapter1> a;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory2), (void**)&f))) return bad(L"Direct3D is missing");
        for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++) { DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d); if (!memcmp(&d.AdapterLuid, &g.luid, sizeof(LUID))) break; a.reset(); }
        if (!a) return bad(L"Windows does not list this card for graphics");
        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        HRESULT r = D3D11CreateDevice(a, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_SINGLETHREADED, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        if (FAILED(r)) return bad(fmt(L"Direct3D 11 could not start (%08X)", (unsigned)r));
        if (!g.server) {
            DXGI_SWAP_CHAIN_DESC1 d = {}; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 4; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; { P<IDXGIFactory5> f5; BOOL ok = FALSE; if (SUCCEEDED(f->QueryInterface(__uuidof(IDXGIFactory5), (void**)&f5)) && SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &ok, sizeof ok)) && ok) { d.Flags = swapFlags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING; } } d.Width = cw = S.cw; d.Height = ch = S.ch;
            if (SUCCEEDED(f->CreateSwapChainForHwnd(dev, wnd, &d, nullptr, nullptr, &swap))) { f->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER); window = true; P<IDXGIDevice1> dd; if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice1), (void**)&dd))) dd->SetMaximumFrameLatency(8); }
        }
        if (!shaders() || !geometry() || !targets()) { if (err.empty()) err = fmt(L"not enough GPU memory for a %d × %d scene", w, h); return false; }
        return true;
    }
    // Draws one frame. ms gets the time the card needed for a finished frame, or 0.
    bool frame(float t, int iters, int furLayers, bool twice, double& ms) {
        layers = furLayers;
        // Fast frames queue up to eight deep, so the card always has the next one waiting. Slow ones
        // queue two deep, so the window stays responsive.
        ms = 0; const int depth = took > 25 ? 2 : took > 6 ? 4 : SLOTS;
        for (int k = 0; k <= SLOTS - depth; k++) { double m = 0; if (!finish(slot[(cur + k) % SLOTS], m)) return false; if (m > ms) ms = took = m; }
        Slot& s = slot[cur]; cur = (cur + 1) % SLOTS; s.timed = twice && s.span && s.t0 && s.t1; if (s.timed) { ctx->Begin(s.span); ctx->End(s.t0); }
        common(t, iters); shadowPass(); mainPass(ldrA);
        if (twice) {
            shadowPass(); mainPass(ldrB);
            if (testOption(L"NWR_TEST_FAULT") && g_sceneFrames % 5 == 4) { D3D11_BOX b = { (UINT)w / 3, (UINT)h / 3, 0, (UINT)w / 3 + 4, (UINT)h / 3 + 4, 1 }; uint32_t px[16] = {}; ctx->UpdateSubresource(ldrB.t, 0, &b, px, 16, 0); }
            UINT zero[4] = {}; ctx->ClearUnorderedAccessViewUint(tilesU, zero); ctx->OMSetRenderTargets(0, nullptr, nullptr);
            ID3D11ShaderResourceView* v[2] = { ldrA.s, ldrB.s }; ID3D11UnorderedAccessView* u = tilesU;
            ctx->CSSetShader(cs, nullptr, 0); ctx->CSSetShaderResources(0, 2, v); ctx->CSSetUnorderedAccessViews(0, 1, &u, nullptr); ctx->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
            v[0] = v[1] = nullptr; u = nullptr; ctx->CSSetShaderResources(0, 2, v); ctx->CSSetUnorderedAccessViews(0, 1, &u, nullptr); ctx->CopyResource(s.stage, tilesB);
        }
        s.twice = twice; s.used = true;
        // Under load the picture is shown 60 times a second at most and never waits for the monitor.
        if (window && (!twice || nowSec() - shown >= 1 / 61.0)) { shown = nowSec(); if (!present(!twice)) return false; }
        if (s.timed) { ctx->End(s.t1); ctx->End(s.span); } ctx->End(s.query); ctx->Flush();
        return SUCCEEDED(dev->GetDeviceRemovedReason()) || lost();
    }
private:
    P<ID3D11Device> dev; P<ID3D11DeviceContext> ctx; P<IDXGISwapChain1> swap; int cw = 0, ch = 0; double last = 0;
    P<ID3D11VertexShader> vGrass; P<ID3D11PixelShader> pGrass, pFace; P<ID3D11VertexShader> vMesh, vShadow, vFull, vFur, vFlag; P<ID3D11PixelShader> pFur, pFlag, pFire; P<ID3D11BlendState> glow; P<ID3D11ShaderResourceView> logoS, wordS; P<ID3D11BlendState> blend; P<ID3D11PixelShader> pMesh, pFloor, pSky, pBright, pBlur, pTone, pShow, pLabel; P<ID3D11Texture2D> labT; P<ID3D11ShaderResourceView> labS; int labW = 0, labH = 0; double labAt = 0; P<ID3D11ComputeShader> cs; P<ID3D11InputLayout> il;
    P<ID3D11Buffer> vb, ib, cb, tilesB, flagB; P<ID3D11UnorderedAccessView> tilesU; P<ID3D11ShaderResourceView> flagS, noiseS, shadowS;
    P<ID3D11Texture2D> shadowT, depthT; P<ID3D11DepthStencilView> shadowD, depthD; P<ID3D11SamplerState> s0, s1, s2; P<ID3D11DepthStencilState> dsOn, dsOff; P<ID3D11RasterizerState> rs, rsBias;
    Tex hdr, bl1, bl2, ldrA, ldrB; P<ID3D11RenderTargetView> back; Mesh bl[3]; Mesh sp, sb, fl, fur, flag, core, wall, part[9]; int layers = 24; UINT total = 0; CB c;
    enum { SLOTS = 8 }; struct Slot { P<ID3D11Query> query, span, t0, t1; P<ID3D11Buffer> stage; bool used = false, twice = false, timed = false; } slot[SLOTS]; UINT64 lastEnd = 0, idle = 0, busy = 0; int cur = 0; double took = 100, shown = 0; UINT swapFlags = 0;

    bool bad(const std::wstring& s) { err = s; return false; }
    bool lost() { HRESULT r = dev->GetDeviceRemovedReason(); return bad(fmt(L"the graphics driver stopped or reset (%08X)", (unsigned)r)); }
    static std::pair<const void*, SIZE_T> res(int i) { HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_SHADER + i), RT_RCDATA); return { LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r) }; }
    bool shaders() {
        auto r = [](int i) { return res(i); }; HRESULT e = 0; auto x = [&](HRESULT q) { if (FAILED(q)) e = q; };
        x(dev->CreateVertexShader(r(0).first, r(0).second, nullptr, &vMesh)); x(dev->CreateVertexShader(r(1).first, r(1).second, nullptr, &vShadow)); x(dev->CreateVertexShader(r(2).first, r(2).second, nullptr, &vFull));
        x(dev->CreatePixelShader(r(3).first, r(3).second, nullptr, &pMesh)); x(dev->CreatePixelShader(r(4).first, r(4).second, nullptr, &pFloor)); x(dev->CreatePixelShader(r(5).first, r(5).second, nullptr, &pSky));
        x(dev->CreatePixelShader(r(6).first, r(6).second, nullptr, &pBright)); x(dev->CreatePixelShader(r(7).first, r(7).second, nullptr, &pBlur)); x(dev->CreatePixelShader(r(8).first, r(8).second, nullptr, &pTone)); x(dev->CreatePixelShader(r(9).first, r(9).second, nullptr, &pShow));
        x(dev->CreateComputeShader(r(10).first, r(10).second, nullptr, &cs)); x(dev->CreateVertexShader(r(11).first, r(11).second, nullptr, &vFur)); x(dev->CreatePixelShader(r(12).first, r(12).second, nullptr, &pFur)); x(dev->CreateVertexShader(r(13).first, r(13).second, nullptr, &vFlag)); x(dev->CreatePixelShader(r(14).first, r(14).second, nullptr, &pFlag)); x(dev->CreatePixelShader(r(15).first, r(15).second, nullptr, &pFire)); x(dev->CreatePixelShader(r(16).first, r(16).second, nullptr, &pLabel)); x(dev->CreateVertexShader(r(17).first, r(17).second, nullptr, &vGrass)); x(dev->CreatePixelShader(r(18).first, r(18).second, nullptr, &pGrass)); x(dev->CreatePixelShader(r(19).first, r(19).second, nullptr, &pFace));
        D3D11_BLEND_DESC bd = {}; auto& b0 = bd.RenderTarget[0]; b0.BlendEnable = TRUE; b0.SrcBlend = D3D11_BLEND_SRC_ALPHA; b0.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; b0.BlendOp = b0.BlendOpAlpha = D3D11_BLEND_OP_ADD; b0.SrcBlendAlpha = D3D11_BLEND_ONE; b0.DestBlendAlpha = D3D11_BLEND_ZERO; b0.RenderTargetWriteMask = 15; x(dev->CreateBlendState(&bd, &blend)); b0.SrcBlend = D3D11_BLEND_ONE; x(dev->CreateBlendState(&bd, &glow));
        D3D11_INPUT_ELEMENT_DESC d[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
        x(dev->CreateInputLayout(d, 4, r(0).first, r(0).second, &il));
        return SUCCEEDED(e) || bad(fmt(L"the shaders could not be loaded (%08X)", (unsigned)e));
    }
    bool geometry() {
        core = ring(2.0f, 0.15f, 300, 24); part[0] = shroud(); part[1] = fins(); part[2] = board(); part[3] = gold(); part[4] = metal(); part[5] = dark(); part[6] = led(); part[7] = blades(); part[8] = hub(); bl[0] = block(1, 1, 0.13f, 0.05f); bl[1] = block(1.22f, 0.95f, 0.20f, 0.05f); bl[2] = block(0.5f, 0.5f, 0.5f, 0.12f, 8); sp = sphere(128, 64); sb = sphere(48, 24); fur = ring(2.0f, 0.15f, 300, 22);          // few triangles, so the load follows the pixels
        for (int i = 0; i <= 160; i++) for (int j = 0; j <= 50; j++) { V v = {}; v.p[0] = -14 + 28.f * i / 160; v.p[1] = -1.5f + 8.1f * j / 50; v.n[2] = 1; v.t[0] = 1; flag.v.push_back(v); } grid(flag, 160, 50);
        for (int i = 0; i < 4; i++) { V v = {}; v.p[0] = i & 1 ? 150.f : -150.f; v.p[2] = i & 2 ? 60.f : -150.f; v.p[1] = -1.5f; v.n[1] = 1; v.t[0] = 1; fl.v.push_back(v); } fl.i = { 0, 1, 2, 2, 1, 3 };
        for (int i = 0; i < 4; i++) { V v = {}; v.p[0] = i & 1 ? 18.f : -18.f; v.p[1] = i & 2 ? 11.f : -1.5f; v.n[2] = 1; v.t[0] = 1; wall.v.push_back(v); } wall.i = { 0, 1, 2, 2, 1, 3 };
        std::vector<V> v; std::vector<uint32_t> i; std::vector<Mesh*> all = { &core, &bl[0], &bl[1], &bl[2], &sp, &sb, &fl, &fur, &flag, &wall }; for (auto& q : part) all.push_back(&q); for (Mesh* m : all) { m->base = (UINT)v.size(); m->first = (UINT)i.size(); v.insert(v.end(), m->v.begin(), m->v.end()); i.insert(i.end(), m->i.begin(), m->i.end()); }
        D3D11_BUFFER_DESC d = {}; D3D11_SUBRESOURCE_DATA s = {}; HRESULT e = 0; auto x = [&](HRESULT q) { if (FAILED(q)) e = q; };
        d.ByteWidth = (UINT)(v.size() * sizeof(V)); d.BindFlags = D3D11_BIND_VERTEX_BUFFER; s.pSysMem = v.data(); x(dev->CreateBuffer(&d, &s, &vb));
        d.ByteWidth = (UINT)(i.size() * 4); d.BindFlags = D3D11_BIND_INDEX_BUFFER; s.pSysMem = i.data(); x(dev->CreateBuffer(&d, &s, &ib));
        d.ByteWidth = sizeof(CB); d.BindFlags = D3D11_BIND_CONSTANT_BUFFER; x(dev->CreateBuffer(&d, nullptr, &cb));
        d.ByteWidth = TILES * 4; d.BindFlags = D3D11_BIND_UNORDERED_ACCESS; d.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; d.StructureByteStride = 4; x(dev->CreateBuffer(&d, nullptr, &tilesB)); if (SUCCEEDED(e)) x(dev->CreateUnorderedAccessView(tilesB, nullptr, &tilesU));
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE; x(dev->CreateBuffer(&d, nullptr, &flagB)); if (SUCCEEDED(e)) x(dev->CreateShaderResourceView(flagB, nullptr, &flagS));
        d.BindFlags = 0; d.MiscFlags = 0; d.StructureByteStride = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; D3D11_QUERY_DESC q = { D3D11_QUERY_EVENT, 0 };
        for (auto& k : slot) { x(dev->CreateBuffer(&d, nullptr, &k.stage)); x(dev->CreateQuery(&q, &k.query)); D3D11_QUERY_DESC a = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, b = { D3D11_QUERY_TIMESTAMP, 0 }; dev->CreateQuery(&a, &k.span); dev->CreateQuery(&b, &k.t0); dev->CreateQuery(&b, &k.t1); }
        D3D11_SAMPLER_DESC sd = {}; sd.Filter = D3D11_FILTER_ANISOTROPIC; sd.MaxAnisotropy = 8; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; sd.MaxLOD = 100; sd.ComparisonFunc = D3D11_COMPARISON_NEVER; x(dev->CreateSamplerState(&sd, &s0));
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.MaxAnisotropy = 1; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; x(dev->CreateSamplerState(&sd, &s1));
        sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT; sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; x(dev->CreateSamplerState(&sd, &s2));
        D3D11_DEPTH_STENCIL_DESC dd = {}; dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL; x(dev->CreateDepthStencilState(&dd, &dsOff)); dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; x(dev->CreateDepthStencilState(&dd, &dsOn));
        D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; x(dev->CreateRasterizerState(&rd, &rs)); rd.SlopeScaledDepthBias = 2; x(dev->CreateRasterizerState(&rd, &rsBias));
        // Tiling value noise in four channels
        const int N = 1024; std::vector<uint8_t> px(N * N * 4); auto hs = [](uint32_t a) { a ^= a >> 16; a *= 0x7feb352dU; a ^= a >> 15; a *= 0x846ca68bU; return (a ^ (a >> 16)) & 1023; };
        for (int c0 = 0; c0 < 4; c0++) { std::vector<float> f(N * N, 0.f); float amp = 0.5f; for (int cell = 128; cell >= 2; cell /= 2, amp *= 0.6f) { int g = N / cell; for (int y = 0; y < N; y++) for (int z = 0; z < N; z++) {
            int X = z / cell, Y = y / cell; float u = (z % cell) / (float)cell, w2 = (y % cell) / (float)cell; u = u * u * (3 - 2 * u); w2 = w2 * w2 * (3 - 2 * w2);
            auto a = [&](int p, int q2) { return hs(((q2 % g) * g + p % g) * 4 + c0 + cell * 7919) / 1023.f; }; f[y * N + z] += amp * ((a(X, Y) * (1 - u) + a(X + 1, Y) * u) * (1 - w2) + (a(X, Y + 1) * (1 - u) + a(X + 1, Y + 1) * u) * w2); } }
            for (int k = 0; k < N * N; k++) px[k * 4 + c0] = (uint8_t)std::min(255.f, f[k] * 210); }
        D3D11_TEXTURE2D_DESC td = {}; td.Width = td.Height = N; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS; P<ID3D11Texture2D> nt; x(dev->CreateTexture2D(&td, nullptr, &nt));
        { auto lg = res(IDR_LOGO_MASK - IDR_SHADER); P<ID3D11Texture2D> lt; td.Width = td.Height = 256; x(dev->CreateTexture2D(&td, nullptr, &lt)); if (lt && lg.second == 256 * 256 * 4) { ctx->UpdateSubresource(lt, 0, nullptr, lg.first, 1024, 0); x(dev->CreateShaderResourceView(lt, nullptr, &logoS)); if (logoS) ctx->GenerateMips(logoS); } }
        {   // the words on the chips
            const int TW = 1024, TH = 512; HDC dc = CreateCompatibleDC(nullptr); BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = TW; bi.bmiHeader.biHeight = -TH; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; void* bits = nullptr; HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (b) {
                HFONT fo = CreateFontW(-250, 0, 0, 0, 600, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Barlow SemiBold"); HGDIOBJ ob = SelectObject(dc, b), of = SelectObject(dc, fo); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
                RECT a = { 0, 0, TW, TH / 2 }, m = { 0, TH / 2, TW, TH }; SetTextCharacterExtra(dc, 10); DrawTextW(dc, L"GPU", -1, &a, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP); DrawTextW(dc, L"MEMORY", -1, &m, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP); GdiFlush();
                std::vector<uint8_t> g(TW * TH); for (int k = 0; k < TW * TH; k++) g[k] = ((uint8_t*)bits)[k * 4 + 1]; SelectObject(dc, of); SelectObject(dc, ob); DeleteObject(fo); DeleteObject(b);
                D3D11_TEXTURE2D_DESC q = td; q.Width = TW; q.Height = TH; q.MipLevels = 0; q.Format = DXGI_FORMAT_R8_UNORM; P<ID3D11Texture2D> t; x(dev->CreateTexture2D(&q, nullptr, &t)); if (t) { ctx->UpdateSubresource(t, 0, nullptr, g.data(), TW, 0); x(dev->CreateShaderResourceView(t, nullptr, &wordS)); if (wordS) ctx->GenerateMips(wordS); }
            }
            DeleteDC(dc);
        }
        if (nt) { ctx->UpdateSubresource(nt, 0, nullptr, px.data(), N * 4, 0); x(dev->CreateShaderResourceView(nt, nullptr, &noiseS)); if (noiseS) ctx->GenerateMips(noiseS); }
        return SUCCEEDED(e) || bad(fmt(L"the scene could not be created (%08X)", (unsigned)e));
    }
    bool tex(Tex& t, int W_, int H_, DXGI_FORMAT f) {
        D3D11_TEXTURE2D_DESC d = {}; d.Width = t.w = std::max(1, W_); d.Height = t.h = std::max(1, H_); d.MipLevels = d.ArraySize = 1; d.Format = f; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        return SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &t.t)) && SUCCEEDED(dev->CreateRenderTargetView(t.t, nullptr, &t.r)) && SUCCEEDED(dev->CreateShaderResourceView(t.t, nullptr, &t.s));
    }
    bool depth(P<ID3D11Texture2D>& t, P<ID3D11DepthStencilView>& v, int W_, int H_, ID3D11ShaderResourceView** s) {
        D3D11_TEXTURE2D_DESC d = {}; d.Width = std::max(1, W_); d.Height = std::max(1, H_); d.MipLevels = d.ArraySize = 1; d.Format = s ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_D32_FLOAT; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_DEPTH_STENCIL | (s ? D3D11_BIND_SHADER_RESOURCE : 0);
        if (FAILED(dev->CreateTexture2D(&d, nullptr, &t))) return false;
        D3D11_DEPTH_STENCIL_VIEW_DESC q = {}; q.Format = DXGI_FORMAT_D32_FLOAT; q.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D; if (FAILED(dev->CreateDepthStencilView(t, &q, &v))) return false;
        if (!s) return true; D3D11_SHADER_RESOURCE_VIEW_DESC r = {}; r.Format = DXGI_FORMAT_R32_FLOAT; r.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; r.Texture2D.MipLevels = 1; return SUCCEEDED(dev->CreateShaderResourceView(t, &r, s));
    }
    bool targets() {
        return tex(hdr, w, h, DXGI_FORMAT_R11G11B10_FLOAT) && tex(bl1, w / 4, h / 4, DXGI_FORMAT_R11G11B10_FLOAT) && tex(bl2, w / 4, h / 4, DXGI_FORMAT_R11G11B10_FLOAT)
            && tex(ldrA, w, h, DXGI_FORMAT_R8G8B8A8_UNORM) && tex(ldrB, w, h, DXGI_FORMAT_R8G8B8A8_UNORM) && depth(depthT, depthD, w, h, nullptr) && depth(shadowT, shadowD, 2048, 2048, &shadowS);
    }
    void srv(int i, ID3D11ShaderResourceView* v) { ctx->PSSetShaderResources(i, 1, &v); }
    void put() { ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0); }
    void view(int W_, int H_) { D3D11_VIEWPORT v = { 0, 0, (float)W_, (float)H_, 0, 1 }; ctx->RSSetViewports(1, &v); }
    void full(Tex* t, ID3D11RenderTargetView* r, int W_, int H_, ID3D11PixelShader* p) { ID3D11RenderTargetView* v = t ? t->r.p : r; ctx->OMSetRenderTargets(1, &v, nullptr); view(W_, H_); ctx->VSSetShader(vFull, nullptr, 0); ctx->PSSetShader(p, nullptr, 0); ctx->Draw(3, 0); }
    void common(float t, int iters) {
        memset(&c, 0, sizeof c); 
        // The camera stands still. Only the shake near 100 C moves it.
        const float turn = 0.30f, dist = 6.3f; c.eye[0] = dist * sinf(turn); c.eye[1] = 1.30f; c.eye[2] = dist * cosf(turn); c.eye[3] = t; memcpy(eye0, c.eye, 12); { const float home[3] = { 0, 0.08f, 0 }; Mat q = look(eye0, home); for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) cam0[k][i] = q.m[i][k]; 
          // The memory chip stands at the lower right, whatever the shape of the picture. The GPU is twice as large and
          // gets the left edge. In narrow pictures it is a bit smaller, or it would hide the card.
          const float z = 4.49f, W_ = 0.45f * w / h * z, A = std::min(2.4f, std::max(1.f, (float)w / h)), x = (0.80f - 0.18f * std::max(0.f, A - 1.3333f)) * 0.45f * std::min(A, (float)w / h) * z, big = std::min(1.04f, W_ * 0.30f), xg = -std::min(W_ - big * 1.18f, 2.60f);
          for (int i = 0; i < 3; i++) { c.spot[i] = eye0[i] - z * cam0[2][i] + x * cam0[0][i]; c.spotB[i] = eye0[i] - z * cam0[2][i] + xg * cam0[0][i]; } c.spot[3] = 0.47f; c.spotB[3] = big; } c.par[0] = (float)iters; c.par[1] = (float)w; c.par[2] = (float)h; float at[3] = { 0, 0.08f, 0 };
        { const float j = fx.shake * 0.055f, a = j * sinf(t * 71), b = j * sinf(t * 89 + 2); c.eye[0] += a; at[0] += a * 0.4f; c.eye[1] += b; at[1] += b * 1.4f; } c.heat[0] = fx.warm; c.heat[3] = fx.fire; c.heat[1] = fx.haze; c.heat[2] = fx.shake;
        float k = 1 / 0.45f, zn = 0.5f, zf = 80; Mat pr = { { { k * h / w, 0, 0, 0 }, { 0, k, 0, 0 }, { 0, 0, zf / (zn - zf), -1 }, { 0, 0, zn * zf / (zn - zf), 0 } } }; Mat lk = look(c.eye, at); c.vp = mul(lk, pr); for (int i = 0; i < 3; i++) { c.camX[i] = lk.m[i][0]; c.camY[i] = lk.m[i][1]; c.camZ[i] = lk.m[i][2]; } c.camX[3] = fx.red; c.camY[3] = fx.flame; c.camZ[3] = fx.cold;
        float le[3] = { 5.04f, 9.12f, 6.0f }, o[3] = {}; Mat lp = { { { 1 / 4.4f, 0, 0, 0 }, { 0, 1 / 4.4f, 0, 0 }, { 0, 0, -1 / 24.f, 0 }, { 0, 0, 0, 1 } } }; c.lightVp = mul(look(le, o), lp); time = t;
        UINT st = sizeof(V), of = 0; ID3D11Buffer* v = vb; ctx->IASetVertexBuffers(0, 1, &v, &st, &of); ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0); ctx->IASetInputLayout(il); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        v = cb; ctx->VSSetConstantBuffers(0, 1, &v); ctx->PSSetConstantBuffers(0, 1, &v); ID3D11SamplerState* s[3] = { s0, s1, s2 }; ctx->PSSetSamplers(0, 3, s); srv(0, noiseS); srv(5, logoS); srv(6, wordS);
    }
    // Waits for one queued frame and reads what the comparison found.
    bool finish(Slot& s, double& ms) {
        if (!s.used) return true;
        s.used = false;
        BOOL done; HRESULT q; while ((q = ctx->GetData(s.query, &done, sizeof done, 0)) == S_FALSE) Sleep(1);
        if (FAILED(q)) return lost();
        double n = nowSec(); ms = last > 0 ? (n - last) * 1000 : 0; last = n;
        // The card's own clock tells how long it had nothing from the scene between two frames.
        if (s.timed) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {}; UINT64 a = 0, b = 0;
            if (ctx->GetData(s.span, &dj, sizeof dj, 0) == S_OK && ctx->GetData(s.t0, &a, 8, 0) == S_OK && ctx->GetData(s.t1, &b, 8, 0) == S_OK && !dj.Disjoint && b > a && dj.Frequency) {
                if (lastEnd && a < lastEnd + dj.Frequency) { if (a > lastEnd) idle += a - lastEnd; busy += b - std::max(a, lastEnd); } lastEnd = b;
                if (busy + idle > dj.Frequency) { g_sceneIdle = (int)(idle * 1000 / (busy + idle)); idle = busy = 0; }
            } else lastEnd = 0;
        } else lastEnd = 0;
        if (s.twice) {
            D3D11_MAPPED_SUBRESOURCE m; if (FAILED(ctx->Map(s.stage, 0, D3D11_MAP_READ, 0, &m))) return lost();
            const uint32_t* v = (const uint32_t*)m.pData; uint32_t now = GetTickCount(), n2 = 0;
            for (int i = 0; i < TILES; i++) if (v[i]) { n2++; g_scenePixels += v[i]; S.badUntil[i] = now + 3000; }
            ctx->Unmap(s.stage, 0); g_sceneErrors += n2; g_sceneFrames++;
        }
        return true;
    }
    float time = 0, eye0[3] = {}, cam0[3][3] = {};          // the camera without the shake
    static constexpr float BALL[3][4] = { { 0.66f, 0.66f, 0.68f, 0.38f }, { 0.52f, 0.18f, 0.55f, 0.28f }, { 0.16f, 0.36f, 0.72f, 0.34f } };     // color and radius
    Mat ball(int i) { const float a = time * 0.31415927f, at[3] = { 4.35f, 5.05f, 5.72f }, q = at[i] + 0.22f * sinf(a * 2 + i * 2), r = BALL[i][3]; return place(r, 0, 2.95f * cosf(q), -1.5f + r + 0.05f + 0.12f * fabsf(sinf(a * 10 + i)), 2.95f * sinf(q)); }
    void objects(bool shaded) {
        const float a = time * 0.31415927f;                            // two turns in the 40 second loop
        auto draw = [&](Mesh& m, const Mat& w2, float r, float g, float b, float rough, float red = 0, float light = 0) { c.world = w2; c.color[0] = r; c.color[1] = g; c.color[2] = b; c.color[3] = rough; c.par2[0] = red; c.par2[3] = light; put(); ctx->DrawIndexed((UINT)m.i.size(), m.first, m.base); };
        if (shaded) { ctx->VSSetShader(vMesh, nullptr, 0); ctx->PSSetShader(pMesh, nullptr, 0); } else { ctx->VSSetShader(vShadow, nullptr, 0); ctx->PSSetShader(nullptr, nullptr, 0); }
        // The card floats, sways and shows its fans
        const float pitch = -0.10f + 0.10f * sinf(a * 2), cp = cosf(pitch), sp2 = sinf(pitch), j = fx.shake * 0.02f; const Mat tilt = { { { 1, 0, 0, 0 }, { 0, cp, sp2, 0 }, { 0, -sp2, cp, 0 }, { 0, 0, 0, 1 } } };
        const Mat card = mul(tilt, place(1.28f, 0.42f * sinf(a), j * sinf(time * 83), 0.50f + 0.07f * sinf(a * 3) + j * sinf(time * 97 + 1), 0)); const float red = std::max(fx.red * 0.55f, fx.fire);
        draw(part[0], card, 0.045f, 0.047f, 0.052f, 0.42f); draw(part[1], card, 0.55f, 0.56f, 0.58f, 0.34f, red * red * 0.8f); draw(part[2], card, 0.015f, 0.022f, 0.02f, 0.5f); draw(part[3], card, 0.85f, 0.58f, 0.17f, 0.28f);
        draw(part[4], card, 0.30f, 0.31f, 0.33f, 0.36f); draw(part[5], card, 0.018f, 0.018f, 0.02f, 0.5f); draw(part[6], card, (0.55f + 0.45f * fx.warm) * (1 - 0.85f * fx.cold), 0.68f * (1 - 0.55f * fx.warm) * (1 - 0.92f * fx.red) * (1 - 0.35f * fx.cold), 0.04f + 0.9f * fx.cold, 0.4f, 0, 2.2f);
        for (int i = 0; i < 3; i++) { float q = fx.fan[i], cq = cosf(q), sq = sinf(q); Mat f = mul(Mat{ { { cq, -sq, 0, 0 }, { sq, cq, 0, 0 }, { 0, 0, 1, 0 }, { FANX[i], 0, 0.155f, 1 } } }, card); draw(part[7], f, 0.085f, 0.088f, 0.095f, 0.36f); draw(part[8], f, 0.05f, 0.05f, 0.055f, 0.3f); }
        draw(core, place(1, a, 0, -1.25f, 0), 0.05f, 0.05f, 0.02f, 0.6f);
        // Three balls around the ring. The front right belongs to the face.
        for (int i = 0; i < 3; i++) { Mat m = ball(i); if (shaded) draw(sp, m, BALL[i][0] * 0.5f, BALL[i][1] * 0.5f, BALL[i][2] * 0.5f, 0.6f); else draw(sp, m, 0, 0, 0, 0.6f); }
        // The GPU and a memory chip stand at the front and look at you, one left and one right of the ring.
        if (shaded) ctx->PSSetShader(pFace, nullptr, 0);
        for (int s = 0; s < 2; s++) {
            const auto& F = fx.look[s]; const float* q = s ? c.spot : c.spotB; const float R = q[3], k = F.mix * F.mix * (3 - 2 * F.mix), yaw = s ? 0.20f : -0.20f;
            const float at[3] = { q[0], -1.5f + R * (s ? 0.95f : 1.f) + 0.13f + 0.05f * fabsf(sinf(a * 8 + s)) + fx.shake * 0.02f * sinf(time * 91 + s), q[2] };
            float b[3], r2[3], u[3]; for (int i = 0; i < 3; i++) b[i] = eye0[i] - at[i]; norm(b); for (int i = 0; i < 3; i++) b[i] -= cam0[0][i] * yaw; b[1] *= 0.75f; norm(b);
            { const float* x = cam0[0]; float d = x[0] * b[0] + x[1] * b[1] + x[2] * b[2]; for (int i = 0; i < 3; i++) r2[i] = x[i] - d * b[i]; } norm(r2); cross(b, r2, u);      // level in the picture
            auto box = [&](float x, float y, float z, float sx, float sy, float sz) { Mat m = {}; for (int i = 0; i < 3; i++) { m.m[0][i] = r2[i] * R * sx; m.m[1][i] = u[i] * R * sy; m.m[2][i] = b[i] * R * sz; m.m[3][i] = at[i] + R * (r2[i] * x + u[i] * y + b[i] * z); } m.m[3][3] = 1; return m; };
            draw(bl[s], box(0, 0, 0, 1, 1, 1), (float)F.before, (float)F.face, k, 0.5f, F.none, (float)s);
            if (s) for (int side = -1; side <= 1; side += 2) for (int n = 0; n < 7; n++) { float y = (n - 3) * 0.25f; draw(bl[2], box(side * 1.29f, y, -0.02f, 0.22f, 0.11f, 0.06f), 0, 0, 1, 0.5f, 0, 2); draw(bl[2], box(side * 1.385f, y, -0.13f, 0.06f, 0.11f, 0.26f), 0, 0, 1, 0.5f, 0, 2); }
        }
    }
    void furPass(int n) {
        ctx->VSSetShader(vFur, nullptr, 0); ctx->PSSetShader(pFur, nullptr, 0); ctx->OMSetBlendState(blend, nullptr, ~0u);
        auto coat = [&](Mesh& m, const Mat& at, int n) {
            c.world = at; for (int k = 0; k < n; k += 10) {            // in groups, so one draw never holds the card for long
                c.par2[1] = (float)k; c.par2[2] = (float)n; put(); ctx->DrawIndexedInstanced((UINT)m.i.size(), std::min(10, n - k), m.first, m.base, 0); if (took > 16 || w * h > 3000000) ctx->Flush();
            } };
        // The far balls first, then the ring, then the near one
        auto one = [&](int i) { memcpy(c.color, BALL[i], 12); c.color[3] = -BALL[i][3]; coat(sb, ball(i), std::max(12, n / 2)); }; one(0); one(2);
        c.color[3] = 1; coat(fur, place(1, time * 0.31415927f, 0, -1.25f, 0), n); one(1);
        ctx->OMSetBlendState(nullptr, nullptr, ~0u);
    }
    void shadowPass() {
        srv(1, nullptr); ctx->OMSetRenderTargets(0, nullptr, shadowD); ctx->ClearDepthStencilView(shadowD, D3D11_CLEAR_DEPTH, 1, 0); view(2048, 2048); ctx->OMSetDepthStencilState(dsOn, 0); ctx->RSSetState(rsBias); c.par[3] = fx.hair; objects(false); ctx->RSSetState(rs);
    }
    void sceneInto(Tex& t, ID3D11DepthStencilView* d) {
        ID3D11RenderTargetView* r = t.r; ctx->OMSetRenderTargets(1, &r, d); ctx->ClearDepthStencilView(d, D3D11_CLEAR_DEPTH, 1, 0); view(t.w, t.h); srv(1, shadowS); c.par[3] = fx.hair; put();
        objects(true);
        { c.world = place(1, 0, 0, 0, 0); put(); ctx->PSSetShader(pFloor, nullptr, 0); ctx->DrawIndexed(6, fl.first, fl.base); }
        ctx->VSSetShader(vFull, nullptr, 0); ctx->PSSetShader(pSky, nullptr, 0); ctx->Draw(3, 0);
        c.world = place(1, 0, 0, 0, 0); put(); ctx->OMSetBlendState(blend, nullptr, ~0u); ctx->VSSetShader(vFlag, nullptr, 0); ctx->PSSetShader(pFlag, nullptr, 0); ctx->DrawIndexed((UINT)flag.i.size(), flag.first, flag.base);
        // the lawn, in groups of layers like the fur
        ctx->VSSetShader(vGrass, nullptr, 0); ctx->PSSetShader(pGrass, nullptr, 0); const int gn = std::max(24, layers * 5 / 8);
        for (int k = 0; k < gn; k += 8) { c.par2[1] = (float)k; c.par2[2] = (float)gn; put(); ctx->DrawIndexedInstanced(6, std::min(8, gn - k), fl.first, fl.base, 0); if (took > 16 || w * h > 3000000) ctx->Flush(); }
        // a wall of flames between the logos and the card
        c.world = place(1, 0, 0, 0, -3.95f); put(); ctx->OMSetBlendState(glow, nullptr, ~0u); ctx->VSSetShader(vMesh, nullptr, 0); ctx->PSSetShader(pFire, nullptr, 0); ctx->DrawIndexed(6, wall.first, wall.base); ctx->OMSetBlendState(nullptr, nullptr, ~0u);
        furPass(layers);                      // last, so hair edges blend with what is behind them
    }
    void mainPass(Tex& out) {
        srv(3, nullptr); sceneInto(hdr, depthD); ctx->OMSetDepthStencilState(dsOff, 0); ctx->OMSetRenderTargets(0, nullptr, nullptr);
        srv(2, hdr.s); full(&bl1, nullptr, bl1.w, bl1.h, pBright);
        c.par2[1] = 1.f / bl1.w; c.par2[2] = 0; put(); srv(2, nullptr); ctx->OMSetRenderTargets(0, nullptr, nullptr); srv(2, bl1.s); full(&bl2, nullptr, bl1.w, bl1.h, pBlur);
        c.par2[1] = 0; c.par2[2] = 1.f / bl1.h; put(); ctx->OMSetRenderTargets(0, nullptr, nullptr); srv(2, bl2.s); full(&bl1, nullptr, bl1.w, bl1.h, pBlur);
        ctx->OMSetRenderTargets(0, nullptr, nullptr); srv(2, hdr.s); srv(3, bl1.s); full(&out, nullptr, w, h, pTone);
        ctx->OMSetRenderTargets(0, nullptr, nullptr); srv(2, nullptr); srv(3, nullptr);
    }
    void label() {
        labAt = nowSec(); HDC dc = CreateCompatibleDC(nullptr); int dpi = dpiOfScene(); SIZE z = labelSize(dc, dpi);
        BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = z.cx; bi.bmiHeader.biHeight = -z.cy; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; void* bits = nullptr;
        HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (b) {
            HGDIOBJ o = SelectObject(dc, b); drawLabel(dc, { 0, 0, z.cx, z.cy }, dpi); GdiFlush();
            if (z.cx != labW || z.cy != labH || !labT) { labS.reset(); labT.reset(); D3D11_TEXTURE2D_DESC d = {}; d.Width = labW = z.cx; d.Height = labH = z.cy; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE; if (SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &labT))) dev->CreateShaderResourceView(labT, nullptr, &labS); }
            if (labT) ctx->UpdateSubresource(labT, 0, nullptr, bits, z.cx * 4, 0);
            SelectObject(dc, o); DeleteObject(b);
        }
        DeleteDC(dc);
    }
    bool present(bool sync) {
        if (cw != S.cw || ch != S.ch || !back) {
            back.reset(); if (cw != S.cw || ch != S.ch) { cw = S.cw; ch = S.ch; if (FAILED(swap->ResizeBuffers(0, cw, ch, DXGI_FORMAT_UNKNOWN, swapFlags))) return lost(); }
            P<ID3D11Texture2D> b; if (FAILED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&b)) || FAILED(dev->CreateRenderTargetView(b, nullptr, &back))) return lost();
        }
        uint32_t f[TILES], now = GetTickCount(); for (int i = 0; i < TILES; i++) { uint32_t u = S.badUntil[i]; f[i] = u && (int32_t)(u - now) > 0; }
        ctx->UpdateSubresource(flagB, 0, nullptr, f, 0, 0); srv(2, ldrA.s); srv(4, flagS); ctx->OMSetDepthStencilState(dsOff, 0); 
        // The picture keeps the shape of the 3D size. Only full screen can leave black bars.
        double k = std::min((double)cw / w, (double)ch / h); int vw = (int)lround(w * k), vh = (int)lround(h * k); if (cw - vw < 3) vw = cw; if (ch - vh < 3) vh = ch; const float black[4] = { 0, 0, 0, 1 }; ctx->ClearRenderTargetView(back, black);
        { ID3D11RenderTargetView* v = back; ctx->OMSetRenderTargets(1, &v, nullptr); D3D11_VIEWPORT q = { (float)((cw - vw) / 2), (float)((ch - vh) / 2), (float)vw, (float)vh, 0, 1 }; ctx->RSSetViewports(1, &q); ctx->VSSetShader(vFull, nullptr, 0); ctx->PSSetShader(pShow, nullptr, 0); ctx->Draw(3, 0);
          // The counter goes on the finished window picture, after the comparison, so it can't disturb it.
          { if (!labS || nowSec() - labAt > 0.2) label(); if (labS) { float z = std::min(1.f, std::min((vw - 8.f) / labW, vh * 0.5f / labH)), m = z < 1 ? 4.f : 10.f; if (z > 0.1f) { D3D11_VIEWPORT p = { (cw - vw) / 2 + m, (ch - vh) / 2 + m, labW * z, labH * z, 0, 1 }; ctx->RSSetViewports(1, &p); srv(2, labS); ctx->PSSetShader(pLabel, nullptr, 0); ctx->Draw(3, 0); } } } }
        ctx->OMSetRenderTargets(0, nullptr, nullptr); srv(2, nullptr); srv(4, nullptr);
        HRESULT r = swap->Present(sync ? 1 : 0, !sync && swapFlags ? DXGI_PRESENT_ALLOW_TEARING : 0); return SUCCEEDED(r) || lost();
    }
};

double threadSec() { FILETIME c, e, k, u; if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) return 0; auto f = [](FILETIME t) { return ((uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime) / 1e7; }; return f(k) + f(u); }
// The face goes by the hot spot as the program shows it, in whole degrees. It changes up at once, and back only
// two degrees below the limit, so it does not flicker there.
static int faceFor(double hot, int now) {
    static const int top[6] = { 60, 80, 85, 90, 95, 98 }; if (hot <= 0) return 0; int t = (int)lround(hot), f = 0; while (f < 6 && t > top[f]) f++;
    while (now > f && t <= top[now - 1] - 2) now--;
    return std::max(f, now);
}
static void sceneMain() {
    const bool full = testOption(L"NWR_TEST_FULL_WORK");
    while (!S.quit) {
        if (!S.shown || !S.have) { g_sceneBusy = false; g_sceneFps10 = 0; Sleep(30); continue; }
        Gpu g; int w, h, gen; { std::lock_guard<std::mutex> l(S.mx); g = S.gpu; w = S.w; h = S.h; gen = S.gen; }
        auto same = [&] { std::lock_guard<std::mutex> l(S.mx); return S.gen == gen; };
        auto r = std::make_unique<Renderer>(); auto cl = std::make_unique<ClScene>(); std::wstring err; bool d3d = g.hasDxgi && r->open(g, w, h, S.wnd);
        if (!d3d) { err = r->err; r.reset(); }
        bool ok = d3d || cl->open(g, w, h, err); S.own = d3d && r->window; InvalidateRect(S.wnd, nullptr, TRUE);
        if (!ok) setFail(L"3D scene: " + err);
        double work = 0.1, start = nowSec(), t0 = start, paint = 0, prev = start, core = 0, peak = 0, shake = 0, flame = 0, spin[3] = {}; int n = 0; double cpu0 = threadSec(), calm = 1; int hold = 0; double was = 48 * 80;
        while (ok && !S.quit && S.shown && same()) {
            bool st = S.stress; double begin = nowSec(), ms = 0; g_sceneBusy = st; if (!st) work = 0.1; if (full) work = 1; const int shape = st ? g_sceneShape.load() : 0; const int lit = shape == 1 ? 24 : shape == 2 ? 96 : 48;
            // The user picks the hair: fewer or more layers and hairs. Automatic only changes the light math.
            const int want = s_hair; static const int LAYERS[4] = { 40, 80, 160, 240 }; static const float SIZE[4] = { 0.5f, 1, 1.6f, 2.2f }; const int hair = LAYERS[want];
            if (hair * lit > was) work = std::max(0.05, work * was / (hair * lit)); was = hair * lit;      // a heavier picture starts small and grows, so no frame gets too long
            float t = (float)((int)(fmod(begin - start, 40.0) * 60) / 60.0);
            if (d3d) {
                double dt = std::min(0.5, begin - prev), ease = 1 - exp(-dt / 1.5), hot, mem, rpm[3]; prev = begin; { std::lock_guard<std::mutex> l(H.mx); core = H.core <= 0 || core <= 0 ? H.core : core + (H.core - core) * ease; hot = H.hottest; mem = H.mem; peak = hot <= 0 || peak <= 0 ? hot : peak + (hot - peak) * ease; for (int i = 0; i < 3; i++) rpm[i] = H.rpm[i]; }
                // The colors follow the GPU core: cold up to 60 C, orange at 80, then fast to dark red.
                // The hot spot shakes the picture from 90 and lights the fire at 95, both strongest at 100. 0 = effects are off.
                auto ramp = [](double v, double a, double b) { double x = std::min(1.0, std::max(0.0, (v - a) / (b - a))); return x * x * (3 - 2 * x); }; auto& X = r->fx;
                X.cold = core > 0 ? (float)(1 - ramp(core, 60, 72)) : 0; X.warm = (float)ramp(core, 60, 80); X.red = (float)ramp(core, 83, 91); X.fire = (float)std::min(1.0, std::max(0.0, (peak - 95) / 5)); X.haze = (float)(0.25 * ramp(core, 70, 85) + 0.75 * ramp(peak, 90, 100));
                shake += (1.4 * std::min(1.0, std::max(0.0, (hot - 90) / 10)) - shake) * ease; X.shake = (float)shake; for (int i = 0; i < 2; i++) { auto& F = X.look[i]; double at = i ? mem : hot; F.none = at < 0; int f = at < 0 ? 2 : faceFor(at, F.face); if (f != F.face && F.mix >= 1) { F.before = F.face; F.face = f; F.mix = 0; } else F.mix = (float)std::min(1.0, F.mix + dt); } flame = fmod(flame + dt * (0.8 + 2.4 * X.fire), 40); X.flame = (float)flame;
                // Real fans turn too fast to see. 1,000 RPM is shown as 0.6 turns a second.
                for (int i = 0; i < 3; i++) { spin[i] = fmod(spin[i] + dt * rpm[i] * 0.0006 * 6.2831853, 6.2831853); r->fx.fan[i] = (float)spin[i]; }
            }
            if (d3d) r->fx.hair = SIZE[want];
            if (d3d) ok = r->frame(t, st ? std::max(2, (int)(lit * work)) : 6, st ? std::max(16, (int)(hair * work)) : std::max(16, (int)(std::min(48, 24 * hair / 80) * calm)), st, ms);
            else {
                uint32_t bad[TILES]; int b = cl->frame(t, st ? std::max(2, (int)(14 * work)) : 2, bad, nullptr); ok = b >= 0; ms = (nowSec() - begin) * 1000;
                if (ok && st) { g_sceneFrames++; g_sceneErrors += b; for (int i = 0; i < TILES; i++) if (bad[i]) { g_scenePixels += bad[i]; S.badUntil[i] = GetTickCount() + 3000; } }
            }
            if (!ok) { setFail(L"3D scene: " + (d3d ? r->err : std::wstring(L"the graphics driver stopped or reset"))); break; }
            // Under load every pixel gets the same amount of work, so a larger scene is a heavier
            // one. Only a card that needs very long for a frame gets less, or Windows resets its driver.
            // Frames stay near 0.1 s, so the desktop keeps moving. Beside another load the scene stays light.
            // After a change it waits until the queued frames are through, or it would act on old numbers.
            if (st && ms > 0 && --hold <= 0) {
                const double aim = g_sceneOnly ? 100 : 40; if (g_sceneOnly && (work >= 1 || ms > aim * 0.6)) g_sceneFull = true;
                if (ms > aim * 1.25) { work = std::max(0.05, work * std::max(0.3, aim / ms)); hold = 3; }
                else if (ms < aim * 0.75 && work < 1) { work = std::min(1.0, work * std::min(2.5, std::max(1.1, sqrt(aim / ms)))); hold = ms > 25 ? 3 : ms > 6 ? 5 : 9; }
            }
            if (!st && ms > 0) { if (ms > 200) calm = std::max(0.3, calm * 0.7); else if (ms < 80) calm = std::min(1.0, calm * 1.1); }      // a slow card at a huge size
            if (!st || !g_sceneOnly) g_sceneFull = false;
            n++; double now = nowSec();
            if (now - t0 >= 1) { g_sceneFps10 = (int)(n * 10 / (now - t0)); double q = threadSec(); g_sceneCpu = (int)((q - cpu0) * 1000 / (now - t0)); cpu0 = q; if (!st) g_sceneIdle = -1; n = 0; t0 = now; }
            if (!S.own && now - paint > 0.25) { paint = now; InvalidateRect(S.wnd, nullptr, FALSE); }
            if (!st) { double left = 1 / 30.0 - (nowSec() - begin); if (left > 0) Sleep((DWORD)(left * 1000)); }
            // Beside another load the scene keeps to 60 frames, so that load gets the rest of the card.
            else if (!g_sceneOnly) { double left = 1 / 60.0 - (nowSec() - begin); Sleep(left > 0 ? (DWORD)(left * 1000) : 0); }
            else if (!d3d) Sleep(0);
        }
        g_sceneBusy = false; g_sceneFps10 = 0; g_sceneIdle = -1;
        if (!ok) { S.own = false; InvalidateRect(S.wnd, nullptr, TRUE); while (!S.quit && S.shown && same()) Sleep(50); if (!S.shown) { std::lock_guard<std::mutex> l(S.mx); S.failure.clear(); } }
    }
}
void sceneStart(HWND wnd) { S.wnd = wnd; S.th = std::thread(sceneMain); }
void sceneStop() {
    S.quit = true; if (!S.th.joinable()) return;
    // Direct3D may send this thread messages while it closes
    std::atomic<bool> done{ false }; std::thread j([&] { S.th.join(); done = true; });
    while (!done) { MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); Sleep(5); }
    j.join();
}

void scenePaint(HDC dc, RECT rc) {
    static HFONT font = nullptr; int dpi = GetDeviceCaps(dc, LOGPIXELSY); if (!font) font = CreateFontW(-MulDiv(14, dpi, 96), 0, 0, 0, 500, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Barlow Medium");
    HBRUSH bg = CreateSolidBrush(RGB(0x0d, 0x14, 0x20)), cell = CreateSolidBrush(RGB(0x1d, 0x3a, 0x5c)), bad = CreateSolidBrush(RGB(0xff, 0x8c, 0x1a));
    FillRect(dc, &rc, bg); std::wstring f = sceneFailure(); int W_ = rc.right - rc.left, H_ = rc.bottom - rc.top; uint32_t now = GetTickCount(); std::wstring s;
    if (!f.empty()) s = f;
    else {
        for (int y = 0; y < TILES_Y; y++) for (int x = 0; x < TILES_X; x++) {
            uint32_t u = S.badUntil[y * TILES_X + x]; RECT q = { rc.left + x * W_ / TILES_X + 1, rc.top + y * H_ / TILES_Y + 1, rc.left + (x + 1) * W_ / TILES_X - 1, rc.top + (y + 1) * H_ / TILES_Y - 1 };
            FillRect(dc, &q, u && (int32_t)(u - now) > 0 ? bad : cell);
        }
        s = L"No display output on this card. The scene is drawn off-screen" + std::wstring(S.stress ? L" and every frame is compared with a second copy." : L". Frames are compared while Stress GPU is on.") + L" Each square is one part of the picture; a wrong one turns orange.";
    }
    int m = MulDiv(12, dpi, 96); RECT t = { rc.left + 2 * m, 0, rc.right - 2 * m, 0 }; HGDIOBJ of = SelectObject(dc, font); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(0xe8, 0xee, 0xf6));
    DrawTextW(dc, s.c_str(), -1, &t, DT_WORDBREAK | DT_CALCRECT); int th = t.bottom; t.right = rc.right - 2 * m; t.top = rc.bottom - m * 2 - th; t.bottom = rc.bottom - m * 2;
    RECT b = { rc.left + m, t.top - m, rc.right - m, rc.bottom - m }; FillRect(dc, &b, bg); DrawTextW(dc, s.c_str(), -1, &t, DT_WORDBREAK); SelectObject(dc, of);
    if (f.empty()) { SIZE z = labelSize(dc, dpi); int e = MulDiv(10, dpi, 96); drawLabel(dc, { rc.left + e, rc.top + e, rc.left + e + z.cx, rc.top + e + z.cy }, dpi); } DeleteObject(bg); DeleteObject(cell); DeleteObject(bad);
}
