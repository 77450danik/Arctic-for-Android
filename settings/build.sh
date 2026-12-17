# Builds F:/projects/pixel6y-build/settings/control.exe, natively: Settings, under the name the shell asks for
set -e
cd "$(dirname "$0")"; O=F:/projects/pixel6y-build/settings; mkdir -p $O; LM="D:/WORK_YT/project arctic/tools/llvm-mingw/bin"
[ -e settings.ico ] || python ../icons/make.py
printf '1 ICON "settings.ico"\n' > $O/settings.rc
"$LM/aarch64-w64-mingw32-windres.exe" -I . $O/settings.rc -o $O/settings.res.o
"$LM/aarch64-w64-mingw32-clang++.exe" -std=c++17 -O2 -s -Wall -D_WIN32_WINNT=0x0a00 -DNOMINMAX -municode -mwindows -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables -static \
  -Wl,--gc-sections -include shlwapi.h -o $O/control.exe main.cpp state.cpp draw.cpp $O/settings.res.o \
  -lgdi32 -luser32 -lshell32 -lshlwapi -lcomdlg32 -lole32 -lwindowscodecs -ldwmapi -ladvapi32 -luuid
ls -la $O/control.exe
