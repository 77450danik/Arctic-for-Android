# push.sh file...: puts freshly built files among the application's Windows files and starts the session again
# (explorer.exe and the shell's DLLs go to C: from there; Wine's own DLLs: NT=1 push.sh file...)
export MSYS_NO_PATHCONV=1; P=com.arctic.windows
adb shell am force-stop $P
for f in "$@"; do
  n=$(basename "$f"); d=files/nt/c/windows/system32
  [ "$n" = explorer.exe ] && d=files/nt/c/windows
  [ "$n" = ntexec ] && d=files/nt/usr/bin
  [ -n "$NT" ] && [ "$n" != ntexec ] && case "$n" in *.so) d=files/nt/usr/lib/nt/aarch64-unix ;; *) d=files/nt/usr/lib/nt/aarch64-windows ;; esac
  f=$(cygpath -m "$f" 2>/dev/null)  # adb.exe knows no /f/ paths
  adb push "$f" /data/local/tmp/$n >/dev/null 2>&1 || { echo "$n: not pushed, the old one stays"; continue; }
  adb shell "run-as $P sh -c 'cat /data/local/tmp/$n > $d/$n'; rm -f /data/local/tmp/$n"
  [ -n "$NT" ] && [ "${n##*.}" != so ] && [ "$n" != ntexec ] && adb push "$f" /sdcard/windows/windows/system32/$n >/dev/null 2>&1
  echo "$n: $(wc -c < "$f") here, $(adb shell run-as $P wc -c $d/$n | cut -d' ' -f1) there"
done
D=$(adb shell dumpsys display | grep -o 'mDisplayId=[0-9]*' | sort -u | tail -1 | cut -d= -f2)
adb shell am start --display $D -n $P/.WindowsActivity
