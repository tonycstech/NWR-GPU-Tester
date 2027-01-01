// NWR GPU Tester - shared types
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <atomic>
#include <functional>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <map>

#define NWR_VERSION L"2.9"

std::wstring W(const std::string& s);      // UTF-8 to UTF-16
std::string U(const std::wstring& s);      // UTF-16 to UTF-8
std::wstring fmt(const wchar_t* f, ...);
std::wstring exeDir();
double nowSec();
// NWR_TEST_SOFTWARE=1 lets the program run on a PC without a GPU by using the
// processor instead. For development only; the window title says so.
bool softwareTestMode();
bool testOption(const wchar_t* name);       // extra switches, only honored in that mode

typedef std::optional<double> Val;         // empty = the card does not report it

enum { CONN_AUTO = 0, CONN_8PIN = 1, CONN_16PIN = 2 };

std::wstring driverVersion();                 // NVIDIA only, empty when unknown
struct PowerRow { std::wstring name; Val volts, watts; bool used = true; };
struct FanRow { std::wstring name; Val percent, rpm; };

// One PCIe error counter of the card. Recoveries are listed but are not errors.
struct LinkCount { std::wstring name; std::optional<unsigned long long> now, lo, hi; bool error = true; };
std::optional<unsigned long long> linkTotal(const std::vector<LinkCount>& v);

struct Readings {
    std::vector<LinkCount> linkErrors;
    std::wstring hotNote;        // why the hot spot is missing, when the user can do something
    double driverCore = 0;       // the driver's own GPU temperature, set only when it disagrees with the chip's sensor
    Val core, hot, vram;                            // C
    Val gpuLoad, mcLoad;                            // %
    Val memUsed, memTotal;                          // bytes
    Val coreClock, memClock;                        // MHz
    Val coreVolt;                                   // V
    int genMax = 0, lanesMax = 0, gen = 0, lanes = 0;
    std::wstring perfCap;                           // empty = not reported
    std::vector<PowerRow> power;
    Val totalWatts, limitWatts;
    Val tdpWatts, tdp;                              // what the card is rated for, and the board power in % of it
    bool totalIsChipOnly = false;                   // AMD cards that only report chip power
    std::vector<FanRow> fans;
    bool fansKnown = false;                         // true and empty = card has no fans
    bool laptop = false;                            // the plug row is the laptop's own power input
    bool noRails = false;                           // AMD gives no slot or connector readings
    double when = 0;
};

struct Gpu {
    std::wstring name;
    uint32_t vendor = 0;
    int domain = 0, bus = -1, dev = 0;
    uint64_t vram = 0;
    bool integrated = false;
    bool server = false;                            // data-center card, no display output
    bool hasDxgi = false; LUID luid = {};
    void* clPlatform = nullptr; void* clDevice = nullptr;
    void* nvml = nullptr; void* nvapi = nullptr; int adl = -1;
};

// sensors.cpp
class Sensors {
public:
    void init();                                    // finds every card
    void start();
    void stop();
    std::vector<Gpu> gpus;
    void select(int i) { sel = i; }
    Readings get();                                 // latest readings of the selected card
    std::wstring rawReport(int gpu);
    std::atomic<int> connectorType{ CONN_AUTO };
private:
    void poll();
    std::atomic<int> sel{ 0 };
    std::atomic<bool> quit{ false };
    std::thread th; std::mutex mx; Readings cur; int curGpu = -1;
};
extern Sensors g_sensors;

// hotspot.cpp, for RTX 50 cards. Only the sensor thread calls the first two. The test writes its steps to a file.
std::optional<double> hotSpotRead(const Gpu& g, std::wstring& why);
void hotSpotClose();
bool hotSpotTest(const Gpu& g, const std::wstring& path, const std::wstring& top, int seconds, std::function<Val()> core, std::atomic<bool>& stop, std::wstring& result);

// clstress.cpp
bool clLoad();
struct ClDev { void* platform; void* device; std::wstring name; uint32_t vendor; int domain, bus, dev; uint64_t mem; bool luidOk; LUID luid; bool unified; bool cpu; };
std::vector<ClDev> clDevices();

struct EngineStatus {
    std::atomic<bool> running{ false }, fresh{ false };     // fresh = the numbers belong to the test that runs now
    std::atomic<uint64_t> errors{ 0 };
    std::atomic<uint64_t> units{ 0 };               // passes or batches done
    std::atomic<uint64_t> bytes{ 0 };               // memory under test
    std::mutex mx; std::wstring note, failure; std::vector<std::wstring> events;
    void event(const std::wstring& s) { std::lock_guard<std::mutex> l(mx); events.push_back(s); }
    std::vector<std::wstring> takeEvents() { std::lock_guard<std::mutex> l(mx); auto e = std::move(events); events.clear(); return e; }
    void setNote(const std::wstring& s) { std::lock_guard<std::mutex> l(mx); note = s; }
    void fail(const std::wstring& s) { std::lock_guard<std::mutex> l(mx); if (failure.empty()) failure = s; }
    std::wstring getNote() { std::lock_guard<std::mutex> l(mx); return note; }
    std::wstring getFailure() { std::lock_guard<std::mutex> l(mx); return failure; }
    void reset() { errors = 0; units = 0; bytes = 0; std::lock_guard<std::mutex> l(mx); note.clear(); failure.clear(); events.clear(); }
};
extern EngineStatus g_burn, g_mem;
// How Stress GPU loads the card. Automatic tries them all and keeps the one that draws the most power.
enum { LOAD_AUTO, LOAD_HASH, LOAD_FP32, LOAD_INT, LOAD_MIX, LOAD_FP64, LOAD_BAND, LOAD_SCENE, LOAD_COUNT };
extern const wchar_t* LOAD_NAMES[LOAD_COUNT];
// Stop asks and returns within a quarter of a second. End waits until the card is done, for closing the program.
void burnStart(const Gpu& g, int method); void burnStop(); void burnEnd();
void memStart(const Gpu& g, uint64_t reserveBytes); void memStop(); void memEnd();

// Off-screen scene for cards that Windows gives no graphics driver to
class ClScene {
public:
    bool open(const Gpu& g, int w, int h, std::wstring& err);
    int frame(float t, int iters, uint32_t* tiles, std::vector<uint32_t>* image); // bad tiles, <0 = failed
    void close();
    ~ClScene() { close(); }
private:
    struct Impl; Impl* p = nullptr;
};

// scene.cpp
enum { TILES_X = 32, TILES_Y = 18, TILES = TILES_X * TILES_Y };
void sceneStart(HWND wnd);
void sceneStop();
void sceneConfigure(const Gpu& g, int w, int h);    // restarts the renderer when something changed
void sceneShow(bool on);
void sceneHair(int amount);                         // 0 = less, 1 = normal, 2 = more, 3 = most
void sceneReadings(double core, double hottest, double mem, const double rpm[3]);    // the GPU core colors the scene, the hot spot shakes it, lights the fire and moves the face of the GPU, mem the face of the memory chip (-1 = not reported)
void sceneStress(bool on);                          // full load and frame checking
void sceneWindowSize(int w, int h);
bool sceneDrawsItself();                            // false = the window paints the tile view
void scenePaint(HDC dc, RECT rc);                   // tile view and messages, UI thread
extern std::atomic<uint64_t> g_sceneErrors, g_sceneFrames, g_scenePixels;     // wrong squares, frames compared, wrong pixels
extern std::atomic<int> g_sceneFps10;
extern std::atomic<bool> g_sceneOnly;               // the load engine asks the scene to run alone
double threadSec();                                 // processor time of the calling thread
extern std::atomic<int> g_sceneShape;              // 0 = balanced, 1 = less light math, 2 = more
extern std::atomic<int> g_sceneIdle, g_sceneCpu;   // in 1/1000: the card's time between frames (-1 = not known), and how busy the drawing thread keeps one processor core
extern std::atomic<bool> g_sceneFull;               // the scene has grown to its full load
extern std::atomic<bool> g_scenePreparing;          // the 3D window says that the test is being prepared
extern std::atomic<bool> g_sceneBusy;               // the scene is drawing under stress
std::wstring sceneFailure();
