# Runs in WSL: FEX, the emulator of x86 programs, by the names Windows on ARM has for its own:
# xtajit.dll (32-bit programs, on WoW64) and xtajit64.dll (x64 programs, on ARM64EC)
set -e
T=FEX-2612.1; B=/root/pixel6y; cd $B; export PATH=$B/mingw/bin:$B/cmake/bin:$PATH
if [ ! -x cmake/bin/cmake ]; then v=4.2.1; mkdir -p cmake; curl -fsSL https://github.com/Kitware/CMake/releases/download/v$v/cmake-$v-linux-x86_64.tar.gz | tar xz -C cmake --strip-components=1; fi
[ -d fex ] || git clone -q --depth 1 -b $T https://github.com/FEX-Emu/FEX fex; cd fex
git submodule update -q --init --depth 1 External/fmt External/xxhash External/unordered_dense External/range-v3 External/rpmalloc External/jemalloc_glibc External/vixl External/drm-headers Source/Common/cpp-optparse
mkdir -p $B/out/x86
build() {  # directory, its target and library, the name in Windows, the compiler's target
  # Arctic's ntdll does not export wine_get_version; the dispatcher says the same
  sed -i 's/GetProcAddress(NtDll, "wine_get_version")/GetProcAddress(NtDll, "__wine_unix_call_dispatcher")/' Source/Windows/$1/Module.cpp
  # Wine finds a builtin DLL by the name in its exports
  grep -q xtajit Source/Windows/$1/CMakeLists.txt || printf "set_target_properties($2 PROPERTIES OUTPUT_NAME $3 PREFIX \"\")\n" >> Source/Windows/$1/CMakeLists.txt
  sed -i "s/^LIBRARY.*/LIBRARY $3.dll/" Source/Windows/$1/lib$2.def
  [ -f build-$2/build.ninja ] || cmake -S . -B build-$2 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=../Data/CMake/toolchain_mingw.cmake -DMINGW_TRIPLE=$4 -DENABLE_LTO=False -DBUILD_TESTING=False -DENABLE_JEMALLOC_GLIBC_ALLOC=False > build-$2.log 2>&1 || { tail -20 build-$2.log; return 1; }
  ninja -C build-$2 $2 > build-$2.log 2>&1 || { grep -E "error|FAILED" build-$2.log | head -20; return 1; }
  aarch64-w64-mingw32-strip -o $B/out/x86/$3.dll build-$2/Bin/$3.dll
  # strip may drop the mark of a builtin DLL
  dd bs=32 count=1 seek=2 conv=notrunc status=none if=Source/Windows/wine_builtin.bin of=$B/out/x86/$3.dll
}
build WOW64 wow64fex xtajit aarch64-w64-mingw32
build ARM64EC arm64ecfex xtajit64 arm64ec-w64-mingw32
ls -la $B/out/x86
