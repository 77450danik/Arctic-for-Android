# systrace.sh program.exe seconds [v]: traces the main thread of a program of the session (v: every path)
export MSYS_NO_PATHCONV=1; P=com.arctic.windows; B=/f/projects/pixel6y-build/tools/systrace; cd "$(dirname "$0")"
[ $B -nt systrace.c ] || F:/android-sdk/ndk/29.0.14206865/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe --target=aarch64-linux-android30 -O2 -o F:/projects/pixel6y-build/tools/systrace systrace.c || exit 1
adb push F:/projects/pixel6y-build/tools/systrace /data/local/tmp/systrace >/dev/null 2>&1
adb shell "run-as $P sh -c 'cp /data/local/tmp/systrace files/systrace; chmod 755 files/systrace; files/systrace \$(ps -A -o PID,NAME | grep -i \"$1\" | head -1 | cut -c1-6) $2 $3'"
