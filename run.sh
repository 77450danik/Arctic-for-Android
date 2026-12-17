# run.sh 'C:\program.exe' [args...]: runs a program in the session on the phone and prints what it wrote
export MSYS_NO_PATHCONV=1; P=com.arctic.windows; D=$(adb shell dumpsys display | grep -o 'mDisplayId=[0-9]*' | sort -u | tail -1 | cut -d= -f2)
prog=$1; shift; a=""; [ $# -gt 0 ] && a="--esa args '$(IFS=,; echo "$*")'"
adb shell "am start --display $D -n $P/.WindowsActivity --es run '$prog' $a" >/dev/null; sleep ${W:-4}; adb shell run-as $P cat files/run.log | grep -a -v Fontconfig
