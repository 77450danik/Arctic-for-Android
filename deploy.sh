# Installs the application and its Windows files on the phone connected over adb
export MSYS_NO_PATHCONV=1
cd "$(dirname "$0")"; P=com.arctic.windows; T=F:/projects/pixel6y-build/nt.tar.gz
adb get-state >/dev/null 2>&1 || { echo "no phone"; exit 1; }
adb install -r -t app/out/Arctic.apk 2>&1 | tail -1
adb shell appops set $P MANAGE_EXTERNAL_STORAGE allow
adb shell pm grant $P android.permission.READ_EXTERNAL_STORAGE 2>/dev/null; adb shell pm grant $P android.permission.WRITE_EXTERNAL_STORAGE 2>/dev/null
[ "$1" = app ] && exit 0
adb shell am force-stop $P
adb push $T /data/local/tmp/nt.tar.gz 2>&1 | tail -1
adb shell "run-as $P sh -c 'mkdir -p files && cd files && rm -rf nt && tar xzf /data/local/tmp/nt.tar.gz && chmod 755 nt/usr/bin/* nt/usr/lib/nt/aarch64-unix/* nt/lib/* && cat nt/build && du -sh nt'; rm -f /data/local/tmp/nt.tar.gz"
