# chrome-dist.sh [get]: builds F:/projects/pixel6y-build/chrome.tar.gz, which ARCTIC WINDOWS.bat unpacks onto a C: that has no Chrome:
# Google Chrome for Windows on ARM, its shortcut and its registry (imported once by app/assets/session.sh) with uBlock Origin Lite.
# In the distribution at the user's wish (2026-12-17). Google's terms do not allow handing Chrome on to others: for a public release leave it out.
# The flags: it draws with the phone's GPU through Vulkan (winarctic.drv/vulkan.c), as there is no Direct3D. No sandbox, which on ARM64 looks
# for Windows' own system calls in ntdll.dll (code 40, no page opens with it). AV1 and VP9 go to the phone's decoders (dlls/arcticvideo) in
# this one build of Chrome: after "get" run tools/chrome-video.py and build Wine again.
set -e
export MSYS_NO_PATHCONV=1; cd "$(dirname "$0")"; W=/f/projects/pixel6y-build/chrome; A="D:/WORK_YT/project arctic"; Z="/c/Program Files/7-Zip/7z.exe"
FLAGS='--no-first-run --use-angle=vulkan --ignore-gpu-blocklist --enable-gpu-rasterization --no-sandbox'; EXE='C:\Program Files\Google\Chrome\Application\chrome.exe'
UBLOCK=ddkjiahejlhfcafbddmgiahcphecmpfh  # uBlock Origin Lite in the Chrome Web Store; uBlock Origin itself no longer runs in Chrome
if [ "$1" = get ]; then
  rm -rf $W/dl; mkdir -p $W/dl; cd $W/dl
  curl -fL --retry 5 -o chrome.msi https://dl.google.com/dl/chrome/install/googlechromestandaloneenterprise_arm64.msi
  "$Z" e -y -o. chrome.msi Binary.GoogleChromeInstaller >/dev/null; "$Z" x -y -osetup Binary.GoogleChromeInstaller >/dev/null
  "$Z" x -y -oupdater setup/updater.7z >/dev/null; "$Z" x -y -oinstaller "$(find updater -name '*_chrome_installer*.exe' | head -1)" >/dev/null
  "$Z" x -y -ochrome installer/chrome.7z >/dev/null; rm -rf chrome.msi Binary* setup updater installer
fi
T=$W/dist; rm -rf $T; D="$T/Program Files/Google/Chrome"; M="$T/ProgramData/Microsoft/Windows/Start Menu/Programs"; mkdir -p "$D" "$M" $T/windows/temp
cp -r $W/dl/chrome/Chrome-bin "$D/Application"
echo '{"distribution":{"skip_first_run_ui":true,"suppress_first_run_default_browser_prompt":true,"do_not_create_desktop_shortcut":true,"do_not_create_taskbar_shortcut":true},"browser":{"check_default_browser":false}}' > "$D/Application/initial_preferences"
python "$A/ci/mklnk.py" "$(cygpath -m "$M")/Google Chrome.lnk" "$EXE" "$FLAGS"
sed "s/--no-first-run/$FLAGS/g" "$A/runtime/registry/chrome.reg" > $T/windows/temp/arctic-chrome.reg
# installed by itself at the first start, and the user may turn it off; without the bar about --no-sandbox and the line about an "organization"
printf '\r\n[HKEY_LOCAL_MACHINE\\Software\\Policies\\Google\\Chrome]\r\n"ExtensionSettings"="{\\"%s\\":{\\"installation_mode\\":\\"normal_installed\\",\\"update_url\\":\\"https://clients2.google.com/service/update2/crx\\"}}"\r\n"CommandLineFlagSecurityWarningsEnabled"=dword:00000000\r\n"NTPFooterManagementNoticeEnabled"=dword:00000000\r\n' $UBLOCK >> $T/windows/temp/arctic-chrome.reg
# chrome.exe the last: the launcher takes it for the sign that all of Chrome is there
cd $T; E="Program Files/Google/Chrome/Application/chrome.exe"
tar -cf - --owner=0 --group=0 --exclude="$E" "Program Files" ProgramData windows > $W/chrome.tar; tar -rf $W/chrome.tar --owner=0 --group=0 "$E"
gzip -6 -c $W/chrome.tar > $W/../chrome.tar.gz; rm -f $W/chrome.tar; ls -la $W/../chrome.tar.gz; tail -4 windows/temp/arctic-chrome.reg
