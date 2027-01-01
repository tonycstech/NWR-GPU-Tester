// Build tool: compiles scene.hlsl entry points with Microsoft's d3dcompiler_47.dll.
#include <windows.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <string>
int main(int c, char** v) {   // hlslc in.hlsl outdir entry:profile...
    auto f = (decltype(&D3DCompile))(void*)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
    FILE* i = fopen(v[1], "rb"); std::string s; char b[4096]; size_t n; while ((n = fread(b, 1, 4096, i)) > 0) s.append(b, n); fclose(i);
    for (int k = 3; k < c; k++) {
        std::string e = v[k], p = e.substr(e.find(':') + 1); e = e.substr(0, e.find(':')); ID3DBlob *o = 0, *m = 0;
        HRESULT h = f(s.data(), s.size(), v[1], 0, 0, e.c_str(), p.c_str(), D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &o, &m);
        if (m) printf("%s", (char*)m->GetBufferPointer());
        if (FAILED(h)) { printf("FAILED %s %08lx\n", e.c_str(), h); return 1; }
        FILE* w = fopen((std::string(v[2]) + "/" + e + ".dxbc").c_str(), "wb"); fwrite(o->GetBufferPointer(), 1, o->GetBufferSize(), w); fclose(w);
        printf("%s %u bytes\n", e.c_str(), (unsigned)o->GetBufferSize());
    }
}
