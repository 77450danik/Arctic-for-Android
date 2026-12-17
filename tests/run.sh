# run.sh [name...]: runs tests/<name>.bat in the Windows session on the phone; prints only what failed
export MSYS_NO_PATHCONV=1; cd "$(dirname "$0")/.."; H=$(cygpath -m "$PWD")
for t in ${*:-robocopy cmd}; do
  echo "== $t"
  adb push "$H/tests/$t.bat" "/sdcard/windows/windows/temp/$t.bat" >/dev/null 2>&1
  bash tools/win.sh "%SystemRoot%/temp/$t.bat" 2>&1 | grep -a -E 'BAD|=====|^      |no session|rror'
done
