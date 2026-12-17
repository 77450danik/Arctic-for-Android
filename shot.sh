# shot.sh name: a screenshot of the Windows display into F:/projects/pixel6y-build/shots (black while frames go straight
# into the encoder: adb shell setprop debug.arctic.refresh 0 before scrcpy starts)
export MSYS_NO_PATHCONV=1; mkdir -p /f/projects/pixel6y-build/shots
ID=$(adb shell dumpsys SurfaceFlinger --display-id | grep -a scrcpy | sed "s,.*Display \([0-9]*\).*scrcpy\,\([0-9]*\).*,\2 \1," | sort -n | tail -1 | cut -d" " -f2)
adb exec-out screencap -p -d $ID > /f/projects/pixel6y-build/shots/$1.png; ls -la /f/projects/pixel6y-build/shots/$1.png
