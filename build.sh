#!/bin/bash
# Builds NWR-GPU-Tester.exe on Linux with mingw-w64. Shaders: ./build.sh shaders (needs wine and d3dcompiler_47.dll in tools/)
set -e; cd "$(dirname "$0")"; mkdir -p obj
CXX=x86_64-w64-mingw32-g++-posix
if [ "$1" = shaders ]; then
  $CXX -O1 -static tools/hlslc.cpp -o tools/hlslc.exe
  ${WINERUN:-env} WINEDLLOVERRIDES=d3dcompiler_47=n ${WINECMD-wine} tools/hlslc.exe src/scene.hlsl res vsMesh:vs_5_0 vsShadow:vs_5_0 vsFull:vs_5_0 psMesh:ps_5_0 psFloor:ps_5_0 psSky:ps_5_0 psBright:ps_5_0 psBlur:ps_5_0 psTone:ps_5_0 psShow:ps_5_0 csCompare:cs_5_0 vsFur:vs_5_0 psFur:ps_5_0 vsFlag:vs_5_0 psFlag:ps_5_0 psFire:ps_5_0 psLabel:ps_5_0 vsGrass:vs_5_0 psGrass:ps_5_0 psFace:ps_5_0
  exit
fi
F="-std=c++17 -O2 -Wall -Wno-cast-function-type -Wno-missing-field-initializers -Isrc -Iobj -D_WIN32_WINNT=0x0A00 -DCL_USE_DEPRECATED_OPENCL_1_2_APIS"
ln -sfn /usr/include/CL obj/CL
for s in sensors hotspot clstress scene main; do
  if [ src/$s.cpp -nt obj/$s.o ] || [ src/common.h -nt obj/$s.o ]; then $CXX $F -c src/$s.cpp -o obj/$s.o & P="$P $!"; fi
done; for p in $P; do wait $p; done
x86_64-w64-mingw32-windres -Isrc -Ires src/app.rc -O coff obj/app.res
$CXX -O2 -s -static -mwindows -municode obj/{sensors,hotspot,clstress,scene,main}.o obj/app.res -o NWR-GPU-Tester.exe \
  -ld3d11 -ldxgi -ldxguid -luuid -lgdiplus -lgdi32 -lcomctl32 -lcomdlg32 -lshell32 -lole32 -ladvapi32 -lsetupapi -lcfgmgr32 -lpdh -ldwmapi -luxtheme -lwinmm -lshlwapi
ls -l NWR-GPU-Tester.exe
