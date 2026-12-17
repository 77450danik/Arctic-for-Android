# Runs in WSL: configures (first time) and builds Wine for Android ARM64. Output: /root/pixel6y/out
export LC_ALL=C LANG=C
cd /root/pixel6y
B=$PWD; NDK=$B/ndk/toolchains/llvm/prebuilt/linux-x86_64; T=aarch64-linux-android30; LIBS=$B/sysroot/usr/lib
export PATH=$B/mingw/bin:$PATH CCACHE_DIR=$B/ccache
mkdir -p build && cd build
off=""; for d in nvcuda winhvplatform winebth.sys winbth.sys wineusb.sys windowsusb.sys winusb winusb.sys wpdshext winex11.drv winewayland.drv winwayland.drv wineandroid.drv winegstreamer winedmo windmo winebus.sys winbus.sys sane.ds gphoto2.ds opencl ctapi32 gameosd hamam fsquirt arcticwall; do off="$off --disable-$(echo $d | tr . _)"; done
for n in $(seq 24 43); do off="$off --disable-d3dx9_$n"; done; for n in $(seq 33 43); do off="$off --disable-d3dx10_$n --disable-d3dcompiler_$n"; done; for n in $(seq 0 10); do off="$off --disable-xactengine3_$n --disable-xactengine2_$n"; done; for n in $(seq 0 7); do off="$off --disable-xaudio2_$n --disable-x3daudio1_$n --disable-xapofx1_$n"; done
if [ ! -f Makefile ] || [ -n "$RECONF" ]; then
  ../src/configure --host=$T --with-wine-tools=$B/tools --enable-archs=${ARCHS:-arm64ec,aarch64,i386} --prefix=/usr --exec-prefix=/usr --libdir=/usr/lib GRADLE=/bin/true --disable-tests --disable-win16 \
    --with-mingw=llvm-mingw --with-freetype --with-gnutls --with-vulkan --without-opengl --without-alsa --without-pulse --without-oss --without-x --without-wayland --without-fontconfig \
    --without-dbus --without-cups --without-sdl --without-udev --without-usb --without-gphoto --without-sane --without-v4l2 --without-pcap --without-netapi --without-gssapi --without-krb5 \
    --without-capi --without-opencl --without-pcsclite --without-gstreamer --without-ffmpeg --without-unwind --without-gettext $off \
    CC="ccache $NDK/bin/$T-clang" CXX="ccache $NDK/bin/$T-clang++" AR=$NDK/bin/llvm-ar RANLIB=$NDK/bin/llvm-ranlib STRIP=$NDK/bin/llvm-strip \
    aarch64_CC="ccache aarch64-w64-mingw32-clang" i386_CC="ccache i686-w64-mingw32-clang" arm64ec_CC="ccache arm64ec-w64-mingw32-clang" PKG_CONFIG=false CPPFLAGS="-idirafter $B/inc -idirafter $B/inc/freetype2" FREETYPE_CFLAGS="-idirafter $B/inc/freetype2" GNUTLS_CFLAGS="-idirafter $B/inc" \
    FREETYPE_LIBS="-L$LIBS -lfreetype" GNUTLS_LIBS="-L$LIBS -lgnutls" CFLAGS="-O2 -g0 -w" CROSSCFLAGS="-O2 -g0 -w" LDFLAGS="-L$LIBS -Wl,--allow-shlib-undefined" > conf.log 2>&1 || { tail -15 conf.log; grep -B2 -A12 "error:" config.log | tail -30; exit 1; }
  grep -i "warn\|won't\|not supported\|development files" conf.log | head -20; grep "SONAME_LIB\(FREETYPE\|GNUTLS\|VULKAN\)" include/config.h
fi
sed -i "s/libvulkan.so.1/libvulkan.so/" include/config.h
nice make -k -j${J:-7} ${TARGETS:-all} > make.log 2>&1; echo "make: $?"
grep -E "error:|Error [0-9]|undefined symbol" make.log | grep -v "ignored" | cut -c1-220 | sort | uniq -c | sort -rn | head -${N:-40}
