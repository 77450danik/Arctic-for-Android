# Puts Google Chrome for Windows on ARM onto the phone's C: and makes it the browser there; the session has to be open.
# For a phone that has a C: already; what a new C: gets comes with DESKTOP: chrome-dist.sh.
# The flags: it draws with the phone's GPU through Vulkan (winarctic.drv/vulkan.c), as there is no Direct3D; AV1 and VP9 go
# to the phone's decoders (dlls/arcticvideo: for a new version of Chrome run tools/chrome-video.py and build). No sandbox, which on ARM64 looks for
# Windows' own system calls in ntdll.dll (code 40, no page opens with it).
set -e
export MSYS_NO_PATHCONV=1; cd "$(dirname "$0")/.."; W=/f/projects/pixel6y-build/chrome; A="D:/WORK_YT/project arctic"; Z="/c/Program Files/7-Zip/7z.exe"
FLAGS='--no-first-run --use-angle=vulkan --ignore-gpu-blocklist --enable-gpu-rasterization --no-sandbox'; EXE='C:\Program Files\Google\Chrome\Application\chrome.exe'
D="/sdcard/windows/Program Files/Google/Chrome/Application"
if [ "$1" = get ]; then
  rm -rf $W/dl; mkdir -p $W/dl; cd $W/dl
  curl -fL --retry 5 -o chrome.msi https://dl.google.com/dl/chrome/install/googlechromestandaloneenterprise_arm64.msi
  "$Z" e -y -o. chrome.msi Binary.GoogleChromeInstaller >/dev/null; "$Z" x -y -osetup Binary.GoogleChromeInstaller >/dev/null
  "$Z" x -y -oupdater setup/updater.7z >/dev/null; "$Z" x -y -oinstaller "$(find updater -name '*_chrome_installer*.exe' | head -1)" >/dev/null
  "$Z" x -y -ochrome installer/chrome.7z >/dev/null; rm -rf chrome.msi Binary* setup updater installer
  echo '{"distribution":{"skip_first_run_ui":true,"suppress_first_run_default_browser_prompt":true,"do_not_create_desktop_shortcut":true,"do_not_create_taskbar_shortcut":true},"browser":{"check_default_browser":false}}' > chrome/Chrome-bin/initial_preferences
  adb shell "rm -rf '$D'; mkdir -p '$D'"; (cd chrome/Chrome-bin && tar -cf - .) | adb exec-in "tar -xf - -C '$D'"; cd - >/dev/null
fi
python "$A/ci/mklnk.py" F:/projects/pixel6y-build/chrome/chrome.lnk "$EXE" "$FLAGS"
adb push F:/projects/pixel6y-build/chrome/chrome.lnk "/sdcard/windows/ProgramData/Microsoft/Windows/Start Menu/Programs/Google Chrome.lnk" | tail -1
sed "s/--no-first-run/$FLAGS/g" "$A/runtime/registry/chrome.reg" > $W/chrome.reg
adb push F:/projects/pixel6y-build/chrome/chrome.reg /sdcard/windows/windows/temp/chrome.reg | tail -1
bash tools/win.sh 'reg import C:\windows\temp\chrome.reg & del C:\windows\temp\chrome.reg'
