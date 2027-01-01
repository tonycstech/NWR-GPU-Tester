// NWR GPU Tester - GPU load and memory test. Uses OpenCL because it reaches
// gaming cards and data-center cards alike, also when a card has no display driver.
#include "common.h"
#include "resource.h"
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>

EngineStatus g_burn, g_mem;

#define CLF(n) static decltype(&::n) p_##n;
#define CL_LIST(X) X(clGetPlatformIDs) X(clGetPlatformInfo) X(clGetDeviceIDs) X(clGetDeviceInfo) X(clCreateContext) X(clCreateCommandQueue) X(clCreateProgramWithSource) \
    X(clBuildProgram) X(clGetProgramBuildInfo) X(clCreateKernel) X(clSetKernelArg) X(clEnqueueNDRangeKernel) X(clCreateBuffer) X(clEnqueueReadBuffer) X(clEnqueueWriteBuffer) \
    X(clEnqueueCopyBuffer) X(clGetEventInfo) X(clReleaseEvent) X(clReleaseMemObject) X(clReleaseKernel) X(clReleaseProgram) X(clReleaseCommandQueue) X(clReleaseContext) X(clFlush) X(clFinish) \
    X(clGetKernelWorkGroupInfo)
CL_LIST(CLF)

bool clLoad() {
    static int state = -1; if (state >= 0) return state;
    HMODULE m = LoadLibraryExW(L"OpenCL.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); bool ok = m != nullptr;
#define GET(n) p_##n = m ? (decltype(p_##n))(void*)GetProcAddress(m, #n) : nullptr; ok = ok && p_##n;
    CL_LIST(GET)
    state = ok; return ok;
}

std::vector<ClDev> clDevices() {
    std::vector<ClDev> r; cl_platform_id pl[16]; cl_uint np = 0;
    if (p_clGetPlatformIDs(16, pl, &np) != 0) return r;
    for (cl_uint i = 0; i < np && i < 16; i++) {
        cl_device_id d[32]; cl_uint nd = 0;
        cl_device_type want = CL_DEVICE_TYPE_GPU | (softwareTestMode() ? CL_DEVICE_TYPE_CPU : 0);
        if (p_clGetDeviceIDs(pl[i], want, 32, d, &nd) != 0) continue;
        for (cl_uint k = 0; k < nd && k < 32; k++) {
            ClDev c = {}; c.platform = pl[i]; c.device = d[k]; c.bus = c.dev = -1; char s[256] = {};
            auto info = [&](cl_device_info q, void* p, size_t n) { return p_clGetDeviceInfo(d[k], q, n, p, nullptr) == 0; };
            if (!info(0x4038, s, 255) || !s[0]) info(CL_DEVICE_NAME, s, 255);       // AMD gives the shop name separately
            c.name = W(s); cl_uint u = 0; info(CL_DEVICE_VENDOR_ID, &u, 4); c.vendor = u & 0xffff;
            cl_ulong g = 0; info(CL_DEVICE_GLOBAL_MEM_SIZE, &g, 8); c.mem = g;
            cl_bool uni = 0; info(CL_DEVICE_HOST_UNIFIED_MEMORY, &uni, 4); c.unified = uni; cl_device_type t = 0; info(CL_DEVICE_TYPE, &t, sizeof t); c.cpu = !(t & CL_DEVICE_TYPE_GPU);
            cl_uint pci[4], bus, slot, dom; unsigned char topo[24];
            if (info(0x410F, pci, 16)) { c.domain = pci[0]; c.bus = pci[1]; c.dev = pci[2]; }
            else if (info(0x4008, &bus, 4) && info(0x4009, &slot, 4)) { c.bus = bus; c.dev = slot >> 3; if (info(0x400A, &dom, 4)) c.domain = dom; }
            else if (info(0x4037, topo, 24)) { c.bus = topo[21]; c.dev = topo[22]; }
            cl_bool lv = 0; if (info(0x106C, &lv, 4) && lv && info(0x106D, &c.luid, 8)) c.luidOk = true;
            r.push_back(c);
        }
    }
    return r;
}

static std::string loadSource() {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_KERNELS), RT_RCDATA);
    return std::string((const char*)LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r));
}
static std::wstring clError(cl_int e) {
    switch (e) {
    case -4: case -5: case -61: return fmt(L"out of GPU memory or driver resources (code %d)", e);
    case -36: case -14: case -9999: return fmt(L"the graphics driver stopped or reset (code %d)", e);
    }
    return fmt(L"driver error %d", e);
}

// One context and queue. Every call checks for errors, the first one is kept.
struct Ctx {
    cl_device_id dev = nullptr; cl_context c = nullptr; cl_command_queue q = nullptr; cl_program prog = nullptr; cl_int err = 0;
    std::vector<cl_mem> mems; std::vector<cl_kernel> kernels; std::deque<cl_event> fly;
    bool ok() const { return err == 0; }
    bool chk(cl_int e) { if (e && !err) err = e; return e == 0; }
    bool open(const Gpu& g, std::wstring& why) {
        dev = (cl_device_id)g.clDevice;
        if (!dev) { why = L"this card has no OpenCL driver. Install the full graphics driver from the card maker."; return false; }
        cl_context_properties pr[] = { CL_CONTEXT_PLATFORM, (cl_context_properties)g.clPlatform, 0 }; cl_int e;
        c = p_clCreateContext(pr, 1, &dev, nullptr, nullptr, &e); if (!chk(e)) { why = clError(e); return false; }
        q = p_clCreateCommandQueue(c, dev, 0, &e); if (!chk(e)) { why = clError(e); return false; }
        std::string s = loadSource(); const char* p = s.c_str(); size_t n = s.size();
        prog = p_clCreateProgramWithSource(c, 1, &p, &n, &e); if (!chk(e)) { why = clError(e); return false; }
        e = p_clBuildProgram(prog, 1, &dev, "", nullptr, nullptr);
        if (!chk(e)) { std::vector<char> log(20000); p_clGetProgramBuildInfo(prog, dev, CL_PROGRAM_BUILD_LOG, log.size() - 1, log.data(), nullptr); why = L"the driver could not build the test code: " + W(std::string(log.data()).substr(0, 300)); return false; }
        return true;
    }
    cl_mem buf(size_t n, const void* init = nullptr) {
        cl_int e; cl_mem m = p_clCreateBuffer(c, CL_MEM_READ_WRITE | (init ? CL_MEM_COPY_HOST_PTR : 0), n, (void*)init, &e);
        if (!chk(e)) return nullptr; mems.push_back(m); return m;
    }
    void drop(cl_mem m) { p_clReleaseMemObject(m); mems.erase(std::remove(mems.begin(), mems.end(), m), mems.end()); }
    cl_kernel kern(const char* n, bool optional = false) {
        cl_int e; cl_kernel k = p_clCreateKernel(prog, n, &e);
        if (e) { if (!optional) chk(e); return nullptr; }
        kernels.push_back(k); return k;
    }
    template <class T> void arg1(cl_kernel k, int i, const T& v) { chk(p_clSetKernelArg(k, i, sizeof(T), &v)); }
    template <class... A> void args(cl_kernel k, const A&... a) { int i = 0; (arg1(k, i++, a), ...); }
    void track(cl_event e) { fly.push_back(e); p_clFlush(q); }
    void run(cl_kernel k, size_t n, size_t local = 0) { cl_event e = nullptr; if (chk(p_clEnqueueNDRangeKernel(q, k, 1, nullptr, &n, local ? &local : nullptr, 0, nullptr, &e))) track(e); }
    void read(cl_mem m, void* p, size_t n) { cl_event e = nullptr; if (chk(p_clEnqueueReadBuffer(q, m, CL_FALSE, 0, n, p, 0, nullptr, &e))) track(e); }
    void copy(cl_mem a, cl_mem b, size_t n) { cl_event e = nullptr; if (chk(p_clEnqueueCopyBuffer(q, a, b, 0, 0, n, 0, nullptr, &e))) track(e); }
    bool idle() { cl_int st = 1; return p_clGetEventInfo(fly.back(), CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof st, &st, nullptr) == 0 && st <= 0; }
    // Waits until at most `keep` commands are pending. Sleeps, so no processor core is burned.
    void wait(size_t keep = 0) {
        double t0 = nowSec();
        while (fly.size() > keep) {
            cl_int st = 1; if (!chk(p_clGetEventInfo(fly.front(), CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof st, &st, nullptr))) st = 0;
            if (st > 0) { if (nowSec() - t0 > 60) { chk(-9999); fly.clear(); return; } Sleep(1); continue; }   // a hung driver never answers
            t0 = nowSec();
            if (st < 0) chk(st);
            p_clReleaseEvent(fly.front()); fly.pop_front();
        }
    }
    ~Ctx() {
        wait(0);
        for (auto k : kernels) p_clReleaseKernel(k);
        for (auto m : mems) p_clReleaseMemObject(m);
        if (prog) p_clReleaseProgram(prog);
        if (q) p_clReleaseCommandQueue(q);
        if (c) p_clReleaseContext(c);
    }
};

// A test runs on its own thread. The window never waits for the graphics card: stopping only asks, waits a moment,
// and leaves the thread to finish by itself. The next test starts when the last one is really gone.
typedef std::shared_ptr<std::atomic<bool>> Flag;
struct Runner {
    std::thread th; Flag stop = std::make_shared<std::atomic<bool>>(true), done = std::make_shared<std::atomic<bool>>(true);
    void start(EngineStatus& e, std::function<void(std::atomic<bool>&)> f) {
        halt(0); e.fresh = false; auto old = std::make_shared<std::thread>(std::move(th)); Flag st = std::make_shared<std::atomic<bool>>(false), dn = std::make_shared<std::atomic<bool>>(false); stop = st; done = dn;
        th = std::thread([&e, old, st, dn, f] { if (old->joinable()) old->join(); e.reset(); e.running = true; e.fresh = true; if (!*st) f(*st); e.running = false; *dn = true; });
    }
    void halt(int ms) { *stop = true; for (int i = 0; i < ms / 5 && !*done; i++) Sleep(5); }
    void finish() { *stop = true; if (th.joinable()) th.join(); }
};
static Runner s_burn, s_memr;

// ------------------------------------------------------------------ GPU load
const wchar_t* LOAD_NAMES[LOAD_COUNT] = { L"Automatic", L"Hash", L"Floating point (FP32)", L"Integer and floating point", L"Math and memory mix", L"Double precision (FP64)", L"Memory bandwidth", L"3D scene only" };
static void burnMain(Gpu g, int method, std::atomic<bool>& stop) {
    Ctx c; struct Load { const char* fn; int id; cl_kernel k; cl_uint loops; };
    std::vector<Load> loads = { { "burn_hash", LOAD_HASH, 0, 1 }, { "burn_fma", LOAD_FP32, 0, 4 }, { "burn_int", LOAD_INT, 0, 4 }, { "burn_mix", LOAD_MIX, 0, 4 }, { "burn_dbl", LOAD_FP64, 0, 4 }, { "burn_band", LOAD_BAND, 0, 1 } };
    const bool soft = softwareTestMode(), fault = testOption(L"NWR_TEST_FAULT"); const size_t N = soft ? 1 << 14 : g.integrated ? 1 << 18 : 1 << 20;
    cl_kernel check = 0; cl_uint zero[4] = {}, errs[4] = {}; cl_mem out = 0, errb = 0; std::vector<size_t> local(loads.size());
    // Batches stay short, so Windows keeps the desktop responsive and does not reset the driver.
    const double target = g.server ? 0.05 : 0.02;
    auto calibrate = [&](Load& l) {
        size_t wg = 0; p_clGetKernelWorkGroupInfo(l.k, c.dev, CL_KERNEL_WORK_GROUP_SIZE, sizeof wg, &wg, nullptr);
        while (c.ok() && !stop) {
            c.arg1(l.k, 1, l.loops); double t = nowSec(); c.run(l.k, N, wg >= 64 ? 64 : 0); c.wait(); t = nowSec() - t;
            if (t > target * 0.6 || l.loops > 4000000) { l.loops = (cl_uint)std::max(1.0, l.loops * std::min(2.0, target / t)); c.arg1(l.k, 1, l.loops); break; }
            l.loops = (cl_uint)std::min<double>(l.loops * std::min(8.0, std::max(2.0, target / std::max(t, 0.002))), 5e6);
        }
        return wg >= 64 ? (size_t)64 : (size_t)0;
    };
    // Builds the compute loads. The 3D scene alone does not need them, so they are only made when one has to run.
    bool made = false; auto ready = [&] {
        if (made) return true; made = true; std::wstring why; g_burn.setNote(L"Preparing the compute load"); if (testOption(L"NWR_TEST_SLOW")) Sleep(8000);
        if (!c.open(g, why)) { g_burn.fail(L"GPU load could not start: " + why); return false; } if (stop) return false;
        for (size_t i = 0; i < loads.size();) { loads[i].k = c.kern(loads[i].fn, true); if (loads[i].k) i++; else loads.erase(loads.begin() + i); }
        cl_kernel fill = c.kern("burn_fill"); check = c.kern("burn_check"); size_t memBytes = soft ? 1 << 24 : g.integrated ? 1 << 26 : 1 << 28;
        cl_ulong maxA = 0; p_clGetDeviceInfo(c.dev, CL_DEVICE_MAX_MEM_ALLOC_SIZE, 8, &maxA, nullptr); while (memBytes > maxA || memBytes > g.vram / 8) memBytes >>= 1;
        out = c.buf(N * 4); errb = c.buf(16, zero); cl_mem mem = c.buf(memBytes);
        if (loads.empty() || !c.ok()) { g_burn.fail(L"GPU load could not start: " + clError(c.err)); return false; }
        cl_uint mask = (cl_uint)(memBytes / 65536 - 1); c.args(fill, mem); c.run(fill, memBytes / 16); c.args(check, out, errb);
        for (auto& l : loads) c.args(l.k, out, l.loops, mem, mask);
        c.wait(); return true;
    };
    // What the card did during a run, for the choice and for the log
    struct Seen { double watts = 0, limit = 0, clock = 0, idle = 0, cpu = 0, fps = 0; int n = 0, nc = 0, ni = 0; std::map<std::wstring, int> cap; uint64_t dry = 0, batches = 0; };
    auto runFor = [&](Load* l, size_t local, double secs, double skip) {
        double t0 = nowSec(), last = 0, cpu = threadSec(); Seen s;
        while (c.ok() && !stop && (secs <= 0 || nowSec() - t0 < secs)) {
            if (l) {
                s.batches++; if (!c.fly.empty() && c.idle()) s.dry++;       // everything was finished before the next batch came
                c.run(l->k, N, local); if (fault && g_burn.units % 50 == 49) { static cl_uint x = 0xDEAD; p_clEnqueueWriteBuffer(c.q, out, CL_TRUE, 4096, 4, &x, 0, nullptr, nullptr); } c.run(check, N); c.read(errb, errs, 16); c.wait(6);
                g_burn.errors = (errs[0] + 1) / 2; g_burn.units++;
            } else Sleep(20);
            Readings r = g_sensors.get();
            if (r.when != last && nowSec() - t0 > skip) {
                last = r.when; if (r.totalWatts) { s.watts += *r.totalWatts; s.n++; } if (r.limitWatts) s.limit = *r.limitWatts; if (r.coreClock) { s.clock += *r.coreClock; s.nc++; } s.cap[r.perfCap]++;
                if (g_sceneOnly && g_sceneBusy) { s.fps = g_sceneFps10 / 10.0; if (g_sceneIdle >= 0) { s.idle += g_sceneIdle / 10.0; s.ni++; } s.cpu = std::max(s.cpu, g_sceneCpu / 10.0); }
            }
        }
        if (l) { s.cpu = std::max(s.cpu, (threadSec() - cpu) * 100 / std::max(0.1, nowSec() - t0)); c.wait(); g_burn.errors = (errs[0] + 1) / 2; }
        if (s.n) s.watts /= s.n; if (s.nc) s.clock /= s.nc; if (s.ni) s.idle /= s.ni; return s;
    };
    auto tell = [&](const std::wstring& name, const Seen& s, bool compute) {
        if (stop || !c.ok()) return; std::wstring t = name + L": ";
        t += s.n ? fmt(L"%.0f W", s.watts) : std::wstring(L"watts not reported"); if (s.n && s.limit > 0) t += fmt(L" (%.0f %% of the limit)", s.watts * 100 / s.limit); if (s.nc) t += fmt(L", %.0f MHz", s.clock);
        const std::wstring* cap = nullptr; int most = 0; for (auto& q : s.cap) if (q.second > most) { most = q.second; cap = &q.first; } if (cap && !cap->empty()) t += L", PerfCap " + cap->substr(0, cap->find(L','));
        if (s.fps > 0) t += fmt(L", %.0f FPS", s.fps); if (s.ni) t += fmt(L", %.1f %% gaps between frames", s.idle); if (compute && s.batches) t += fmt(L", queue empty %.0f %%", s.dry * 100.0 / s.batches);
        g_burn.event(t + fmt(L", CPU thread %.0f %%", std::min(100.0, s.cpu)));
    };
    // A plan is a compute load, the scene in one of its shapes, or both at once.
    struct Plan { int load, shape; double watts; }; static const wchar_t* SHAPE[3] = { L"3D scene", L"3D scene with less light math", L"3D scene with more light math" };
    auto nameOf = [&](const Plan& p) { return p.shape < 0 ? std::wstring(LOAD_NAMES[loads[p.load].id]) : p.load < 0 ? std::wstring(SHAPE[p.shape]) : std::wstring(SHAPE[p.shape]) + L" and " + LOAD_NAMES[loads[p.load].id]; };
    static std::atomic<int> goodShape{ 0 };
    bool power = (bool)g_sensors.get().totalWatts, fixed = method != LOAD_AUTO; Plan best = { 0, -1, 0 }, spare = { 0, -1, 0 };      // the spare needs no 3D window
    if (fixed && method == LOAD_SCENE) {
        best = { -1, goodShape, 0 }; for (int i = 0; !g_sceneBusy && i < 60 && !stop; i++) Sleep(50);       // the scene needs a moment to start
    } else if (!ready()) return;
    else if (fixed) {
        bool found = false; for (size_t i = 0; i < loads.size(); i++) if (loads[i].id == method) { best.load = spare.load = (int)i; found = true; }
        if (!found) g_burn.event(std::wstring(LOAD_NAMES[method]) + L" does not work on this card, using " + LOAD_NAMES[loads[0].id]);
        local[spare.load] = calibrate(loads[spare.load]);
    } else if (power) {
        double secs = soft ? 1.5 : 4, skip = soft ? 0.5 : 1.8;
        auto attempt = [&](Plan p) {
            if (!c.ok() || stop || (p.shape >= 0 && !g_sceneBusy)) return 0.0;
            g_burn.setNote(L"Trying " + nameOf(p)); if (p.shape < 0) local[p.load] = calibrate(loads[p.load]); else { g_sceneShape = p.shape; g_sceneOnly = true; }
            Load* l = p.load < 0 ? nullptr : &loads[p.load]; Seen s = runFor(l, l ? local[p.load] : 0, secs + (p.shape >= 0), skip + (p.shape >= 0)); g_sceneOnly = false; g_sceneShape = 0;
            tell(nameOf(p), s, l != nullptr); p.watts = s.watts; if (p.watts > best.watts * 1.01) best = p; if (p.shape < 0 && p.watts > spare.watts * 1.01) spare = p; return p.watts;
        };
        int band = -1; for (size_t i = 0; i < loads.size(); i++) { attempt({ (int)i, -1, 0 }); if (loads[i].id == LOAD_BAND) band = (int)i; }
        if (g_sceneBusy) {
            double w = 0; int shape = 0; for (int k = 0; k < (g.hasDxgi ? 3 : 1); k++) { double q = attempt({ -1, k, 0 }); if (q > w * 1.01) { w = q; shape = k; } } goodShape = shape;
            attempt({ spare.load, shape, 0 }); if (band >= 0 && band != spare.load) attempt({ band, shape, 0 });
        }
    } else local[0] = calibrate(loads[0]);
    // The scene can only carry the load while it is on screen.
    bool told = false; std::wstring lead = power && !fixed ? L"Heaviest load: " : L"Load: ";
    while (c.ok() && !stop) {
        bool scene = best.shape >= 0 && g_sceneBusy; const Plan& p = scene ? best : best.shape >= 0 ? spare : best;
        if (p.load >= 0 && !made) { if (!ready()) return; local[p.load] = calibrate(loads[p.load]); continue; }
        Load* l = p.load < 0 ? nullptr : &loads[p.load];
        g_burn.setNote(lead + nameOf(p) + (p.watts > 0 ? fmt(L", %.0f W", p.watts) : std::wstring()) + (best.shape >= 0 && !scene ? L", because the 3D window is not drawing" : L"")); g_sceneShape = scene ? p.shape : 0; g_sceneOnly = scene;
        // Once warm, one more line for the log. It shows what holds the card back in the long run.
        if (!told) { Seen s = runFor(l, l ? local[p.load] : 0, soft ? 4 : 30, soft ? 2 : 15); if (g_sceneBusy == scene || best.shape < 0) { tell(L"Warm, " + nameOf(p), s, l != nullptr); told = true; } }
        if (best.shape < 0) runFor(l, local[p.load], 0, 1e9); else while (c.ok() && !stop && g_sceneBusy == scene) runFor(l, l ? local[p.load] : 0, 1, 9);
    }
    g_sceneOnly = false; g_sceneShape = 0;
    if (!c.ok()) g_burn.fail(L"GPU load stopped: " + clError(c.err));
}
void burnStart(const Gpu& g, int method) { s_burn.start(g_burn, [g, method](std::atomic<bool>& stop) { burnMain(g, method, stop); }); }
void burnStop() { s_burn.halt(250); }
void burnEnd() { s_burn.finish(); }

// --------------------------------------------------------------- memory test
static void memMain(Gpu g, uint64_t reserve, std::atomic<bool>& stop) {
    Ctx c; std::wstring why;
    if (!c.open(g, why)) { g_mem.fail(L"Memory test could not start: " + why); return; }
    cl_kernel wr = c.kern("mem_write"), mv = c.kern("mem_move"), ck = c.kern("mem_check");
    cl_ulong maxA = 0; p_clGetDeviceInfo(c.dev, CL_DEVICE_MAX_MEM_ALLOC_SIZE, 8, &maxA, nullptr);
    // Take all free memory except a small part for Windows and the 3D scene.
    Readings r = g_sensors.get(); double total = (double)g.vram, freeB = r.memUsed && r.memTotal ? *r.memTotal - *r.memUsed : total * 0.85;
    double want = freeB - (double)reserve - std::min(total * 0.06, 700e6);
    if (g.integrated) { MEMORYSTATUSEX ms = { sizeof ms }; GlobalMemoryStatusEx(&ms); want = std::min(total * 0.5, ms.ullAvailPhys * 0.5); }
    if (softwareTestMode()) want = 96e6;
    size_t chunk = (size_t)std::min<double>({ (double)maxA, 512.0 * 1048576, std::max(want / 4, 16.0 * 1048576) }) & ~(size_t)0xFFFFF;
    struct Part { cl_mem m, err; cl_uint last[4]; }; std::vector<std::unique_ptr<Part>> parts; cl_uint zero[4] = {};
    size_t items = chunk / 16;
    while (chunk && c.ok() && !stop && ((double)parts.size() + 1) * (double)chunk <= want) {
        auto p = std::make_unique<Part>(); memset(p->last, 0, 16);
        p->m = c.buf(chunk); p->err = c.ok() ? c.buf(16, zero) : nullptr;
        // Memory is only really handed out on first use, so write to it at once.
        if (c.ok()) { c.args(wr, p->m, (cl_uint)parts.size(), 4u, 1u, 0u); c.run(wr, items); c.wait(); }
        if (!c.ok()) {
            if (p->m) c.drop(p->m);
            if ((c.err == -4 || c.err == -5 || c.err == -61) && !parts.empty()) c.err = 0;     // full: test what we have
            break;
        }
        parts.push_back(std::move(p)); g_mem.bytes = parts.size() * (uint64_t)chunk;
        g_mem.setNote(fmt(L"Filling memory, %.1f GiB", g_mem.bytes / 1073741824.0));
    }
    if (parts.empty()) { if (!stop) g_mem.fail(L"Memory test could not start: " + (c.ok() ? std::wstring(L"not enough free GPU memory") : clError(c.err))); return; }
    std::wstring first;
    auto collect = [&] {
        for (auto& p : parts) c.read(p->err, p->last, 16);
        c.wait(); if (!c.ok()) return; uint64_t sum = 0;
        for (size_t i = 0; i < parts.size(); i++) {
            sum += parts[i]->last[0];
            if (parts[i]->last[0] && first.empty()) first = fmt(L"First bad address: %.2f GiB into the test, bits %08X", (i * (double)chunk + parts[i]->last[1] * 16.0) / 1073741824.0, parts[i]->last[2]);
        }
        g_mem.errors = sum;
    };
    uint32_t rnd = GetTickCount() | 1; const wchar_t* names[] = { L"solid bits", L"checkerboard", L"walking bit", L"address", L"random" };
    while (c.ok() && !stop) {
        for (cl_uint mode = 0; mode < 5 && c.ok() && !stop; mode++) {
            rnd = rnd * 1664525u + 1013904223u; cl_uint seed = mode == 0 ? (rnd & 0x10000 ? 0xffffffffu : 0u) : mode == 1 ? (rnd & 0x10000 ? 0xffffffffu : 0u) : rnd, flip = 0;
            g_mem.setNote(first.empty() ? fmt(L"Testing %.1f GiB, %s, pass %llu", g_mem.bytes / 1073741824.0, names[mode], (unsigned long long)g_mem.units + 1) : first);
            auto each = [&](auto f) { for (size_t i = 0; i < parts.size() && c.ok() && !stop; i++) { f(i); c.wait(4); } };
            each([&](size_t i) { c.args(wr, parts[i]->m, (cl_uint)i, mode, seed, flip); c.run(wr, items); });
            if (mode == 4 && testOption(L"NWR_TEST_FAULT")) { static cl_uint x = 0x12345678; p_clEnqueueWriteBuffer(c.q, parts.back()->m, CL_TRUE, 1048576, 4, &x, 0, nullptr, nullptr); }
            for (int k = 0; k < 6 && !stop; k++) { each([&](size_t i) { c.args(mv, parts[i]->m, (cl_uint)i, mode, seed, flip, parts[i]->err); c.run(mv, items); }); flip = ~flip; collect(); }
            for (int k = 0; k < 2 && !stop; k++) each([&](size_t i) { c.args(ck, parts[i]->m, (cl_uint)i, mode, seed, flip, parts[i]->err); c.run(ck, items); });
            // Copy inside the card, then check the copy.
            for (size_t i = 0; i + 1 < parts.size() && c.ok() && !stop; i += 2) {
                c.copy(parts[i]->m, parts[i + 1]->m, chunk); c.args(ck, parts[i + 1]->m, (cl_uint)i, mode, seed, flip, parts[i + 1]->err); c.run(ck, items); c.wait(4);
            }
            collect();
        }
        if (!stop) g_mem.units++;
    }
    c.wait();
    if (!c.ok()) g_mem.fail(L"Memory test stopped: " + clError(c.err));
}
void memStart(const Gpu& g, uint64_t reserve) { s_memr.start(g_mem, [g, reserve](std::atomic<bool>& stop) { memMain(g, reserve, stop); }); }
void memStop() { s_memr.halt(250); }
void memEnd() { s_memr.finish(); }

// ---------------------------------------------------------- off-screen scene
struct ClScene::Impl { Ctx c; cl_kernel r, cmp; cl_mem a, b, tiles; int w, h; };
bool ClScene::open(const Gpu& g, int w, int h, std::wstring& err) {
    close(); p = new Impl; p->w = w; p->h = h;
    if (!p->c.open(g, err)) { close(); return false; }
    p->r = p->c.kern("scene_render"); p->cmp = p->c.kern("scene_compare");
    p->a = p->c.buf((size_t)w * h * 4); p->b = p->c.buf((size_t)w * h * 4); p->tiles = p->c.buf(TILES * 4);
    if (!p->c.ok()) { err = clError(p->c.err); close(); return false; }
    return true;
}
int ClScene::frame(float t, int iters, uint32_t* tiles, std::vector<uint32_t>* image) {
    if (!p) return -1;
    Ctx& c = p->c; static const uint32_t zero[TILES] = {};
    for (int pass = 0; pass < 2; pass++) {
        c.args(p->r, pass ? p->b : p->a, p->w, p->h, t, iters);
        for (int y = 0; y < p->h && c.ok(); y += 128) {          // in strips, to keep each batch short
            size_t off[2] = { 0, (size_t)y }, n[2] = { (size_t)p->w, (size_t)std::min(128, p->h - y) }; cl_event e;
            if (c.chk(p_clEnqueueNDRangeKernel(c.q, p->r, 2, off, n, nullptr, 0, nullptr, &e))) c.track(e);
            c.wait(4);
        }
    }
    cl_event e; if (c.chk(p_clEnqueueWriteBuffer(c.q, p->tiles, CL_FALSE, 0, sizeof zero, zero, 0, nullptr, &e))) c.track(e);
    c.args(p->cmp, p->a, p->b, p->w, p->h, p->tiles); size_t n[2] = { (size_t)p->w, (size_t)p->h };
    if (c.chk(p_clEnqueueNDRangeKernel(c.q, p->cmp, 2, nullptr, n, nullptr, 0, nullptr, &e))) c.track(e);
    c.read(p->tiles, tiles, TILES * 4);
    if (image) { image->resize((size_t)p->w * p->h); c.read(p->a, image->data(), image->size() * 4); }
    c.wait(); if (!c.ok()) return -1;
    int bad = 0; for (int i = 0; i < TILES; i++) bad += tiles[i] != 0;
    return bad;
}
void ClScene::close() { delete p; p = nullptr; }
