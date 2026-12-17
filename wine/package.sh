# Runs in WSL: installs Wine by NT's names into /root/pixel6y/out/nt, stripped
export LC_ALL=C PATH=/root/pixel6y/mingw/bin:$PATH CCACHE_DIR=/root/pixel6y/ccache
B=/root/pixel6y; O=$B/out/nt; S=$B/ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip
cd $B/build; rm -rf $O; mkdir -p $O
make install-lib DESTDIR=$O > install.log 2>&1 || { tail -5 install.log; exit 1; }
cd $O/usr
mv lib/wine lib/nt; mv share/wine share/nt; mv share/nt/wine.inf share/nt/nt.inf
for u in lib/nt/*-unix; do for n in wine wine-preloader; do [ -e $u/$n ] && mv $u/$n $u/$(echo $n | sed s/wine/ntloader/); done; done
rm -rf bin; mkdir -p bin; cp $B/build/server/wineserver bin/ntexec; ln -s ../lib/nt/aarch64-unix/ntloader bin/ntloader
$B/ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android30-clang -O2 -s -o bin/boost "/f/projects/pixel 6y/windows-arm64/wine/boost.c"
rm -rf share/man share/applications include
rm -f lib/nt/aarch64-windows/{winecfg.exe,explorer.exe,desk.cpl,iexplore.exe,bash.exe,wsl.exe,powershell.exe,findstr.exe,clip.exe,robocopy.exe,shutdown.exe,setx.exe,arp.exe,certutil.exe,control.exe} lib/nt/aarch64-windows/*.a lib/nt/aarch64-unix/*.a
# 32-bit programs: their DLLs (SysWOW64) and the emulator (x86/build.sh)
rm -f lib/nt/i386-windows/{winecfg.exe,explorer.exe,desk.cpl,iexplore.exe,bash.exe,wsl.exe,powershell.exe,findstr.exe,clip.exe,robocopy.exe,shutdown.exe,setx.exe,arp.exe,certutil.exe,control.exe} lib/nt/i386-windows/*.a
cp $B/out/x86/xtajit*.dll lib/nt/aarch64-windows/
find lib -name '*.so' -exec $S --strip-unneeded {} +; $S bin/ntexec lib/nt/aarch64-unix/ntloader*
find lib -name '*.dll' -o -name '*.exe' -o -name '*.drv' -o -name '*.sys' -o -name '*.cpl' -o -name '*.ocx' | xargs -P8 -n40 $B/mingw/bin/llvm-strip --strip-debug 2>/dev/null
# what the Unix side loads: the phone image's freetype and gnutls with what they need
mkdir -p $O/lib; cd $B/sysroot/usr/lib
need() { local f=$1; [ -e "$O/lib/$f" ] && return; [ -e "$f" ] || { echo "  from Android: $f"; return; }; cp -L "$f" "$O/lib/$f"; for d in $($B/ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf -d "$f" | sed -n 's/.*NEEDED.*\[\(.*\)\].*/\1/p'); do need $d; done; }
need libfreetype.so.6; need libgnutls.so
ls -la $O/lib; du -sh $O/usr/lib/nt/* $O/usr/share/nt $O/usr/bin $O
$B/ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf -d $O/usr/lib/nt/aarch64-unix/ntdll.so $O/usr/lib/nt/aarch64-unix/win32u.so $O/usr/lib/nt/aarch64-unix/dwmcore.so $O/usr/bin/ntexec | grep NEEDED | sort | uniq -c
ls -la $O/usr/share/nt $O/usr/lib/nt/aarch64-unix | head -60
