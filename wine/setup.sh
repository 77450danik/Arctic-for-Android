# Runs in WSL: libraries of the phone image, host tools, then configure for Android
set -e
cd /root/pixel6y
P="/f/projects/pixel 6y"
if [ ! -d sysroot/usr/lib ]; then mkdir -p sysroot; tar --zstd -xf "$P/dl/imagefs.tzst" -C sysroot --wildcards 'usr/lib/lib*.so*' './usr/lib/lib*.so*' 2>/dev/null || true; fi
rm -f sysroot/usr/lib/libvulkan.so*  # the image's loader: Vulkan is the phone's own libvulkan.so, from the NDK
ls sysroot/usr/lib | wc -l
mkdir -p inc && for d in freetype2 gnutls alsa; do [ -d /usr/include/$d ] && ln -sfn /usr/include/$d inc/$d; done
cd src; perl "/d/WORK_YT/project arctic/ci/wine-names.pl" . | tail -3
perl tools/make_requests; git add -A; perl tools/make_makefiles >/dev/null; autoreconf -fi 2>&1 | tail -3; cd ..
mkdir -p tools && cd tools
[ -f Makefile ] || ../src/configure --enable-win64 --without-x --without-wayland --disable-tests --without-gstreamer CC="ccache gcc" x86_64_CC="ccache x86_64-w64-mingw32-gcc" > conf.log 2>&1
make -j8 __tooldeps__ nls/all > make.log 2>&1 || { tail -20 make.log; exit 1; }
echo tools ok
