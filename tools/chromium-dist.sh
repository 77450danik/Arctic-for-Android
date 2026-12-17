# chromium-dist.sh [get]: builds F:/projects/pixel6y-build/chromium.tar.gz, the browser of the public release: ungoogled-chromium for
# Windows on ARM (BSD, with H.264) and uBlock Origin Lite (GPL-3.0) beside it, both unchanged. ARCTIC WINDOWS.bat unpacks it onto a C:
# that has no browser yet. Google Chrome itself may not be handed on (chrome-dist.sh makes that archive, for one's own use).
# The flags are those of Chrome, see chrome-dist.sh; --load-extension works here, as this is not Google's own build.
set -e
export MSYS_NO_PATHCONV=1; W=/f/projects/pixel6y-build/chromium; A="D:/WORK_YT/project arctic"; Z="/c/Program Files/7-Zip/7z.exe"
V=159.0.8154.58-1.1; SUM=868364c7ac8a79bebee2da0281a6f1cb0c85d550e4209a8e07c45ba4f62930c1; U=2026.1214.1444
P='C:\Program Files\Chromium'; EXE="$P\\Application\\chrome.exe"
FLAGS="--no-first-run --use-angle=vulkan --ignore-gpu-blocklist --enable-gpu-rasterization --no-sandbox --load-extension=\"$P\\uBlock Origin Lite\""
if [ "$1" = get ]; then
  rm -rf $W/dl; mkdir -p $W/dl; cd $W/dl
  curl -fL --retry 5 -o uc.zip https://github.com/ungoogled-software/ungoogled-chromium-windows/releases/download/$V/ungoogled-chromium_${V}_windows_arm64.zip
  echo "$SUM *uc.zip" | sha256sum -c
  curl -fL --retry 5 -o ubol.zip https://github.com/uBlockOrigin/uBOL-home/releases/download/$U/uBOLite_$U.chromium.zip
  "$Z" x -y -ouc uc.zip >/dev/null; "$Z" x -y -oubol ubol.zip >/dev/null
fi
T=$W/dist; rm -rf $T; D="$T/Program Files/Chromium"; M="$T/ProgramData/Microsoft/Windows/Start Menu/Programs"; mkdir -p "$D" "$M" $T/windows/temp
cp -r $W/dl/uc/*/ "$D/Application"; cp -r $W/dl/ubol "$D/uBlock Origin Lite"
echo '{"distribution":{"skip_first_run_ui":true,"suppress_first_run_default_browser_prompt":true,"do_not_create_desktop_shortcut":true,"do_not_create_taskbar_shortcut":true},"browser":{"check_default_browser":false}}' > "$D/Application/initial_preferences"
python "$A/ci/mklnk.py" "$(cygpath -m "$M")/Chromium.lnk" "$EXE" "$FLAGS"
# its registry: Chrome's, by its own names; session.sh imports it once
A="$A" FLAGS="$FLAGS" python - "$(cygpath -m $T)/windows/temp/arctic-chrome.reg" <<'P'
import os, re, sys
s = open(os.environ['A'] + '/runtime/registry/chrome.reg', encoding='utf-8').read().replace('\r\n', '\n')
s = '\n'.join(l for l in s.split('\n') if not l.startswith(';'))
s = s[:s.index('[HKEY_LOCAL_MACHINE\\Software\\Policies\\Google\\Update]')]
s = s.replace('Google\\\\Chrome\\\\Application', 'Chromium\\\\Application').replace('Google Chrome', 'Chromium').replace('Google LLC', 'The Chromium Authors')
s = s.replace('ChromeHTML', 'ChromiumHTM').replace('Chrome HTML Document', 'Chromium HTML Document')
s = s.replace('--no-first-run', os.environ['FLAGS'].replace('\\', '\\\\').replace('"', '\\"'))
# Google as the search; "Recommended": what the user chooses in the settings wins
s += r'''
[HKEY_LOCAL_MACHINE\Software\Policies\Chromium]
"CommandLineFlagSecurityWarningsEnabled"=dword:00000000
"NTPFooterManagementNoticeEnabled"=dword:00000000

[HKEY_LOCAL_MACHINE\Software\Policies\Chromium\Recommended]
"DefaultSearchProviderEnabled"=dword:00000001
"DefaultSearchProviderName"="Google"
"DefaultSearchProviderKeyword"="google.com"
"DefaultSearchProviderSearchURL"="https://www.google.com/search?q={searchTerms}"
"DefaultSearchProviderSuggestURL"="https://www.google.com/complete/search?client=chrome&q={searchTerms}"
'''
open(sys.argv[1], 'w', encoding='utf-8', newline='\r\n').write(s)
P
# chrome.exe the last: the launcher takes it for the sign that all of the browser is there
cd $T; E="Program Files/Chromium/Application/chrome.exe"
tar -cf - --owner=0 --group=0 --exclude="$E" "Program Files" ProgramData windows > $W/c.tar; tar -rf $W/c.tar --owner=0 --group=0 "$E"
gzip -6 -c $W/c.tar > $W/../chromium.tar.gz; rm -f $W/c.tar; ls -la $W/../chromium.tar.gz
