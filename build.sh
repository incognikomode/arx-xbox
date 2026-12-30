#!/bin/bash
# build.sh [version]: builds Arx for the PC, then the same program as an Xbox app (after setup.sh)
#   GAME="C:/Games/Arx Fatalis" bash build.sh 1.0.0.0     GAME is your own copy of the game
set -e; cd "$(dirname "$0")"; source tools/env.sh; VER=${1:-1.0.0.0}; export MSYS2_ARG_CONV_EXCL='*'
[ -n "$GAME" ] && [ -f "$GAME/data.pak" ] || { echo 'set GAME to your Arx Fatalis folder (the one with data.pak)'; exit 1; }
[ -d vcpkg/installed/x64-uwp-static-md ] || { echo "run setup.sh first"; exit 1; }
L=$W/vcpkg/installed; D=$L/x64-windows-static-md; mkdir -p out pkg/data pkg/game
cmake -S src -B build -G Ninja -DICON_TYPE=none -DSDL2_LIBRARY=$D/lib/SDL2-static.lib -DCMAKE_CXX_FLAGS="-DWIN32 -D_WINDOWS -EHsc -DAL_LIBTYPE_STATIC -DSDL_MAIN_HANDLED" -DCMAKE_CXX_STANDARD_LIBRARIES="kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib advapi32.lib winmm.lib imm32.lib version.lib setupapi.lib cfgmgr32.lib avrt.lib opengl32.lib $D/lib/fmt.lib" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$W/vcpkg/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static-md -DBUILD_CRASHREPORTER=OFF -DBUILD_TOOLS=OFF -DBUILD_TESTS=OFF > out/cmake.log 2>&1 || { grep -A8 Error out/cmake.log | head -40; exit 1; }
cmake --build build -j $JOBS > out/build.log 2>&1 || { grep -E 'error|FAILED|unresolved' out/build.log | cut -c1-240 | sort -u | head -40; exit 1; }
echo "PC version: build/arx.exe"
F="/nologo /I$L/x64-uwp-static-md/include /c /std:c++20 /O2 /EHsc /MD /utf-8 /bigobj /D_WIN32_WINNT=0x0A00 /DUNICODE /D_UNICODE /I$D/include/SDL2"
for f in sdl_xbox win_xbox; do cl $F xbox/$f.cpp /Foout/$f.obj > out/$f.log 2>&1 || { grep error out/$f.log | head -20; exit 1; }; done
N=; for l in kernel32 user32 gdi32 advapi32 shell32 ole32 oleaut32 winmm version uuid comdlg32 libcmt dbghelp psapi; do N="$N /nodefaultlib:$l.lib"; done
link /nologo /out:pkg/App.exe /pdb:out/App.pdb /map:out/App.map /debug /incremental:no /ltcg /opt:ref /opt:icf /subsystem:windows /entry:wWinMainCRTStartup /appcontainer $N build/CMakeFiles/arx.dir/ub_arx.cpp.obj out/sdl_xbox.obj out/win_xbox.obj $L/x64-uwp-static-md/lib/{libzs,freetype,OpenAL32,fmt}.lib WindowsApp.lib d3dcompiler.lib oldnames.lib /ignore:4217,4286,4049 > out/link.log 2>&1 || { grep -E 'error' out/link.log | cut -c1-240 | head -20; exit 1; }
RT="$(ls -d "$VSROOT"/VC/Redist/MSVC/*/onecore/x64/Microsoft.VC*.CRT | sort -V | tail -1)"; for f in vcruntime140 vcruntime140_1 msvcp140 msvcp140_atomic_wait; do cp "$RT/$f.dll" pkg/; done
cp -r src/data/core/* xbox/data/* pkg/data/; cp xbox/cfg_xbox.ini xbox/AppxManifest.xml LICENSE pkg/; rm -f pkg/App.exp pkg/App.lib
for d in graph misc; do cp -r "$GAME/$d" pkg/game/; done   # the few loose files of your own game: keep the package to yourself
pwsh -NoProfile -File xbox/package.ps1 "$(w pkg)" "$(w "$ROOT/out/arx.msix")" $VER; ls -la out/arx.msix
