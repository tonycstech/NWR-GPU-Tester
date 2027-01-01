// Test stand-in for atiadlxx.dll, so the AMD sensor code can run without a card. Never shipped.
#include <windows.h>
#include <cstdlib>
#include <cstring>
#define E extern "C" __declspec(dllexport) int
struct Info { int size, index; char udid[256]; int bus, dev, func, vendor; char name[256], display[256]; int present, exist; char path[256], pathExt[256], pnp[256]; int osIndex; };
struct Log { int size; struct { int supported, value; } s[256]; };
E ADL2_Main_Control_Create(void*, int, void** c) { *c = (void*)1; return 0; }
E ADL2_Adapter_NumberOfAdapters_Get(void*, int* n) { *n = 1; return 0; }
E ADL2_Adapter_AdapterInfo_Get(void*, Info* i, int) { i->index = 0; i->bus = 3; i->dev = 0; i->present = i->exist = 1; i->vendor = 1002; strcpy(i->name, "AMD Radeon RX 7900 XTX"); return 0; }
E ADL2_Adapter_DedicatedVRAMUsage_Get(void*, int, int* mb) { *mb = 4400; return 0; }
E ADL2_New_QueryPMLogData_Get(void*, int, Log* l) {
    auto S = [&](int i, int v) { l->s[i].supported = 1; l->s[i].value = v; };
    S(1, 2480); S(2, 2487); S(8, 56); S(9, 80); S(14, 2628); S(15, 41); S(19, 99); S(20, 2); S(21, 876); S(27, 78); S(73, 346);
    char* e = getenv("NWR_FAKE_ADL"); int k = e ? atoi(e) : 0;                 // 0 = new sensor order, 1 = old order, 2 = no link, nothing limits
    if (k != 2) { S(40, 160); S(41, 16); }
    if (k == 1) { for (int i = 52; i <= 72; i++) S(i, 0); S(67, 37); } else { for (int i = 52; i <= 57; i++) S(i, 0); if (!k) S(55, 62); }
    if (k == 3) { S(8, 37); S(9, 56); S(27, 47); S(19, 22); S(21, 672); S(40, 3); S(41, 4); S(52, 13); S(55, 0); S(73, 99); }   // as a real card at rest gave them
    if (k == 4) { S(27, 110); S(52, 80); S(55, 0); }
    return 0;
}
