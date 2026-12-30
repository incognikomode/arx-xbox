#!/bin/bash
# setup.sh: fetches Arx Libertatis and the libraries, and puts our changes in (once; the libraries take a while)
set -e; cd "$(dirname "$0")"; source tools/env.sh
ARX=5b95e4c; VCPKG=cc45850c
[ -d src/.git ] || git clone -c core.autocrlf=false https://github.com/arx/ArxLibertatis src
git -C src checkout -q -f $ARX; git -C src apply --whitespace=nowarn ../port/arx.patch; cp -r port/src/* src/src/
[ -d vcpkg/.git ] || git clone https://github.com/microsoft/vcpkg vcpkg
git -C vcpkg checkout -q $VCPKG; [ -x vcpkg/vcpkg.exe ] || ./vcpkg/bootstrap-vcpkg.bat -disableMetrics
export VCPKG_MAX_CONCURRENCY=$JOBS
[ -f vcpkg/triplets/x64-uwp-static-md.cmake ] || [ -f vcpkg/triplets/community/x64-uwp-static-md.cmake ] || { echo "the Xbox library settings are missing in vcpkg"; exit 1; }
./vcpkg/vcpkg install --triplet x64-windows-static-md --host-triplet x64-windows boost-algorithm boost-circular-buffer boost-config boost-container boost-crc boost-date-time boost-filesystem boost-foreach boost-format boost-interprocess boost-intrusive boost-lexical-cast boost-math boost-mpl boost-parameter boost-preprocessor boost-range boost-static-assert boost-type-traits boost-unordered boost-variant fmt 'freetype[core,zlib]' glm libepoxy openal-soft sdl2 zlib
./vcpkg/vcpkg install --triplet x64-uwp-static-md --host-triplet x64-windows cppwinrt fmt 'freetype[core,zlib]' glm openal-soft zlib
echo "ready: now run build.sh"
