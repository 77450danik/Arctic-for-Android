@echo off
setlocal EnableExtensions EnableDelayedExpansion
chcp 65001 >nul
title Arctic Windows

rem Arctic Windows: installs the app and its Windows files on the phone connected over adb
rem and opens the Windows desktop, at this PC's size and scaling, on a new scrcpy display.
rem Close the window and the session sleeps on the phone; run this again, also on another
rem PC, and it goes on from there.
rem Optional arguments: [serial] [WIDTHxHEIGHT] [dpi]

set "ROOT=%~dp0"
set "BIN=%ROOT%scrcpy"
set "APK=..\Arctic.apk"
set "FILES=..\windows.tar.gz"
set "CHROME=..\chromium.tar.gz"
if exist "%ROOT%chrome.tar.gz" set "CHROME=..\chrome.tar.gz"
set "PKG=com.arctic.windows"
set "ANDROID=com.arctic.windows/com.arctic.desktop.DesktopService"
set "SERIAL=%~1"
set "SIZE=%~2"
set "DPI=%~3"
set "TMPF=%TEMP%\arctic-windows.tmp"
set "LOG=%TEMP%\arctic-windows-scrcpy.log"
set "VBS=%TEMP%\arctic-windows-run.vbs"

if not exist "%BIN%\adb.exe" ( set "MSG=Немає папки scrcpy поруч із цим файлом." & goto fail )
for %%F in (Arctic.apk windows.tar.gz windows.build) do if not exist "%ROOT%%%F" ( set "MSG=Немає %%F поруч із цим файлом." & goto fail )
cd /d "%BIN%"
rem Windows' own timeout and find, whatever else is in PATH.
set "PATH=%BIN%;%SystemRoot%\System32;%PATH%"

echo.
echo   Arctic Windows
echo.
adb start-server >nul 2>&1

rem ---- phone ----
if defined SERIAL goto have_serial
set /a WAITED=0
:wait_dev
set /a COUNT=0
set "UNAUTH="
adb devices > "%TMPF%" 2>nul
for /f "usebackq skip=1 tokens=1,2" %%A in ("%TMPF%") do (
    if "%%B"=="device" (
        set /a COUNT+=1
        set "DEV!COUNT!=%%A"
    )
    if "%%B"=="unauthorized" set "UNAUTH=1"
)
if !COUNT! GEQ 1 goto pick_dev
if !WAITED! EQU 0 (
    if defined UNAUTH (
        echo Дозвольте налагодження USB у вікні на телефоні.
    ) else (
        echo Підключіть телефон кабелем або через adb connect, з увімкненим налагодженням USB.
    )
)
timeout /t 2 /nobreak >nul
set /a WAITED+=2
if !WAITED! GEQ 180 ( set "MSG=Телефон не знайдено." & goto fail )
goto wait_dev

:pick_dev
if !COUNT! EQU 1 ( set "SERIAL=!DEV1!" & goto have_serial )
rem The same phone by cable and by Wi-Fi: the cable.
set "ONE="
set "CABLE="
set "SAME=1"
for /l %%I in (1,1,!COUNT!) do (
    set "N="
    for /f "usebackq delims=" %%M in (`adb -s !DEV%%I! shell -n getprop ro.serialno 2^>nul`) do set "N=%%M"
    if not defined ONE set "ONE=!N!"
    if not "!N!"=="!ONE!" set "SAME="
    if "!DEV%%I::=!"=="!DEV%%I!" set "CABLE=!DEV%%I!"
)
if defined SAME if defined ONE if defined CABLE ( set "SERIAL=!CABLE!" & goto have_serial )
echo Підключено кілька пристроїв:
for /l %%I in (1,1,!COUNT!) do (
    set "M="
    for /f "usebackq delims=" %%M in (`adb -s !DEV%%I! shell -n getprop ro.product.model 2^>nul`) do set "M=%%M"
    echo   %%I. !M!  !DEV%%I!
)
rem adb shell -n: adb must not read the keyboard, or it takes the typed number.
set /a TRIES=0
:ask_dev
set "N="
set /p "N=Номер: "
set "SERIAL="
for /l %%I in (1,1,!COUNT!) do if "!N!"=="%%I" set "SERIAL=!DEV%%I!"
if not defined SERIAL (
    set /a TRIES+=1
    if !TRIES! GEQ 5 ( set "MSG=Пристрій не вибрано." & goto fail )
    echo Немає такого номера.
    goto ask_dev
)

:have_serial
rem The picture's bit rate: the cable carries more than Wi-Fi.
set "RATE=80M"
if not "!SERIAL::=!"=="!SERIAL!" set "RATE=30M"
call :prop ro.product.model MODEL
call :prop ro.build.version.release REL
call :prop ro.build.version.sdk SDK
call :prop ro.product.cpu.abi ABI
if not defined SDK set "SDK=0"
echo !MODEL!, Android !REL!
if !SDK! LSS 30 ( set "MSG=Потрібен Android 11 або новіший." & goto fail )
if not "!ABI!"=="arm64-v8a" ( set "MSG=Потрібен телефон із 64-бітним ARM." & goto fail )

rem windows.build (windows-arm64/dist.sh): the build of windows.tar.gz, the SHA-256 of the app
rem ---- app: install when missing or different from Arctic.apk ----
set "IPATH="
adb -s %SERIAL% shell -n pm path %PKG% > "%TMPF%" 2>nul
for /f "usebackq delims=" %%L in ("%TMPF%") do if not defined IPATH set "IPATH=%%L"
set "NEED=1"
if defined IPATH (
    set "IPATH=!IPATH:package:=!"
    adb -s %SERIAL% shell -n sha256sum !IPATH! > "%TMPF%" 2>nul
    set "RHASH="
    for /f "usebackq tokens=1" %%H in ("%TMPF%") do if not defined RHASH set "RHASH=%%H"
    set "LHASH="
    for /f "usebackq tokens=2" %%H in ("%ROOT%windows.build") do set "LHASH=%%H"
    if /i "!RHASH!"=="!LHASH!" set "NEED="
)
if defined NEED (
    echo Встановлення застосунку...
    adb -s %SERIAL% install -r -g "%APK%" > "%TMPF%" 2>&1
    findstr /c:"Success" "%TMPF%" >nul || goto install_failed
    rem The app the Android desktop had of its own before.
    adb -s %SERIAL% uninstall com.arctic.desktop >nul 2>&1
)

rem ---- Windows files: sent when the phone has others than windows.tar.gz ----
rem C: itself (/sdcard/windows) is kept; its system files are set up anew.
set "LBUILD="
for /f "usebackq tokens=1" %%B in ("%ROOT%windows.build") do set "LBUILD=%%B"
set "RBUILD="
for /f "usebackq" %%B in (`adb -s %SERIAL% shell -n "run-as %PKG% cat files/nt/build 2>/dev/null"`) do set "RBUILD=%%B"
set "SETUP="
if not "!RBUILD!"=="!LBUILD!" (
    set "SETUP=1"
    echo Копіювання файлів Windows...
    adb -s %SERIAL% shell -n am force-stop %PKG% >nul 2>&1
    adb -s %SERIAL% push "%FILES%" /data/local/tmp/nt.tar.gz
    if errorlevel 1 ( set "MSG=Не вдалося скопіювати файли Windows." & goto fail )
    adb -s %SERIAL% shell -n "run-as %PKG% sh -c 'mkdir -p files && cd files && rm -rf nt && tar xzf /data/local/tmp/nt.tar.gz && chmod 755 nt/usr/bin/* nt/usr/lib/nt/aarch64-unix/* nt/lib/*'; rm -f /data/local/tmp/nt.tar.gz" > "%TMPF%" 2>&1
    set "RBUILD="
    for /f "usebackq" %%B in (`adb -s %SERIAL% shell -n "run-as %PKG% cat files/nt/build 2>/dev/null"`) do set "RBUILD=%%B"
    if not "!RBUILD!"=="!LBUILD!" ( echo Не вдалося розпакувати файли Windows: & type "%TMPF%" & goto fail_pause )
)

rem ---- the browser with uBlock (chrome.tar.gz, else chromium.tar.gz): put once on a C: that has none; one that is there stays ----
set "CHROMEIS="
for /f "usebackq" %%B in (`adb -s %SERIAL% shell -n "if [ -e '/sdcard/windows/Program Files/Google/Chrome/Application/chrome.exe' ] || [ -e '/sdcard/windows/Program Files/Chromium/Application/chrome.exe' ] || run-as %PKG% [ -e files/chrome ]; then echo there; else echo none; fi"`) do set "CHROMEIS=%%B"
if not exist "%CHROME%" set "CHROMEIS="
if "!CHROMEIS!"=="none" (
    echo Копіювання браузера...
    adb -s %SERIAL% push "%CHROME%" /data/local/tmp/chrome.tar.gz
    adb -s %SERIAL% shell -n "mkdir -p /sdcard/windows && tar xzf /data/local/tmp/chrome.tar.gz -C /sdcard/windows && run-as %PKG% touch files/chrome && echo unpacked; rm -f /data/local/tmp/chrome.tar.gz" > "%TMPF%" 2>&1
    findstr /c:"unpacked" "%TMPF%" >nul || ( echo Не вдалося встановити браузер: & type "%TMPF%" )
)

rem ---- permissions ----
adb -s %SERIAL% shell -n pm grant %PKG% android.permission.WRITE_SECURE_SETTINGS >nul 2>&1
adb -s %SERIAL% shell -n appops set %PKG% MANAGE_EXTERNAL_STORAGE allow >nul 2>&1
adb -s %SERIAL% shell -n pm grant %PKG% android.permission.READ_EXTERNAL_STORAGE >nul 2>&1
adb -s %SERIAL% shell -n pm grant %PKG% android.permission.WRITE_EXTERNAL_STORAGE >nul 2>&1
rem scrcpy types through a real (UHID) keyboard: no on-screen keyboard while it is there.
adb -s %SERIAL% shell -n settings put secure show_ime_with_hard_keyboard 0 >nul 2>&1
rem Android ends every program of an application that has more than 32 of them: Steam and a browser do
adb -s %SERIAL% shell -n settings put global settings_enable_monitor_phantom_procs false >nul 2>&1

rem The service of the Android mode opens its own desktop on every scrcpy display, over this
rem one: it is turned off; ARCTIC DESKTOP.bat turns it on again. Other services stay.
call :setting secure enabled_accessibility_services CUR
if not defined CUR set "CUR=null"
if not "!CUR:%ANDROID%=!"=="!CUR!" (
    set "NEW=:!CUR!:"
    set "NEW=!NEW::%ANDROID%:=:!"
    set "NEW=!NEW:~1!"
    if defined NEW set "NEW=!NEW:~0,-1!"
    if defined NEW (
        adb -s %SERIAL% shell -n settings put secure enabled_accessibility_services !NEW! >nul 2>&1
    ) else adb -s %SERIAL% shell -n settings delete secure enabled_accessibility_services >nul 2>&1
)

rem ---- display size and density: this PC's screen and Windows scaling ----
rem One PowerShell command (execution policy does not apply to -Command): pixels and effective
rem DPI of the primary monitor, per monitor as Windows scales it.
set "W="
set "H="
set "WINDPI="
powershell -NoProfile -Command "$q=[char]34; $s='[DllImport('+$q+'user32.dll'+$q+')] public static extern bool SetProcessDpiAwarenessContext(IntPtr c); [DllImport('+$q+'user32.dll'+$q+')] public static extern int GetSystemMetrics(int i); [DllImport('+$q+'user32.dll'+$q+')] public static extern IntPtr MonitorFromPoint(long p, int f); [DllImport('+$q+'shcore.dll'+$q+')] public static extern int GetDpiForMonitor(IntPtr m, int t, out uint x, out uint y);'; $x=0; $y=0; try { Add-Type -Namespace Arctic -Name Dpi -MemberDefinition $s; [void][Arctic.Dpi]::SetProcessDpiAwarenessContext([IntPtr](-4)); [void][Arctic.Dpi]::GetDpiForMonitor([Arctic.Dpi]::MonitorFromPoint(0,1),0,[ref]$x,[ref]$y); '' + [Arctic.Dpi]::GetSystemMetrics(0) + ' ' + [Arctic.Dpi]::GetSystemMetrics(1) + ' ' + $x } catch {}" > "%TMPF%" 2>nul
for /f "usebackq tokens=1,2,3" %%A in ("%TMPF%") do ( set "W=%%A" & set "H=%%B" & set "WINDPI=%%C" )

rem ---- refresh rate: the desktop is drawn at the beat of this PC's screen ----
rem The exact rate DWM keeps (59.94, 67.97), in mHz; without it the whole number of the mode. Above
rem 100 Hz an even part of it: 120 gives 60, 144 gives 72, 165 gives 82.5, so every frame shows equally long.
set "MHZ="
powershell -NoProfile -Command "$q=[char]34; $s='[DllImport('+$q+'dwmapi.dll'+$q+')] public static extern int DwmGetCompositionTimingInfo(IntPtr h, byte[] i); [DllImport('+$q+'user32.dll'+$q+')] public static extern IntPtr GetDC(IntPtr h); [DllImport('+$q+'gdi32.dll'+$q+')] public static extern int GetDeviceCaps(IntPtr h, int i);'; try { Add-Type -Namespace Arctic -Name Rate -MemberDefinition $s; $m=1000*[Arctic.Rate]::GetDeviceCaps([Arctic.Rate]::GetDC([IntPtr]::Zero),116); $b=New-Object byte[] 292; $b[0]=36; $b[1]=1; try { if ([Arctic.Rate]::DwmGetCompositionTimingInfo([IntPtr]::Zero,$b) -eq 0) { $n=[BitConverter]::ToUInt32($b,4); $d=[BitConverter]::ToUInt32($b,8); if ($d) { $e=1000.0*$n/$d; if ($m -lt 24000 -or [Math]::Abs($e-$m) -lt 1500) { $m=$e } } } } catch {}; if ($m -lt 24000 -or $m -gt 1000000) { $m=60000 }; $k=[Math]::Ceiling($m/100500); [int]($m/$k) } catch {}" > "%TMPF%" 2>nul
for /f "usebackq tokens=1" %%A in ("%TMPF%") do set "MHZ=%%A"
set /a "MHZ=MHZ+0" 2>nul
if !MHZ! LSS 24000 set "MHZ=60000"
set /a "HZ=(MHZ+500)/1000"
rem The phone's side reads it when the display opens (windows-arm64/scrcpy, app/src/encoder.c).
adb -s %SERIAL% shell -n setprop debug.arctic.refresh !MHZ! >nul 2>&1
if exist "%BIN%\scrcpy-server-arctic" set "SCRCPY_SERVER_PATH=%BIN%\scrcpy-server-arctic"
for /f "tokens=1,2 delims=x" %%A in ("%SIZE%") do ( set "W=%%A" & set "H=%%B" )
if not defined W set "W=1920"
if not defined H set "H=1080"
set /a "W=W+0, H=H+0" 2>nul
if !W! LSS 640 ( set "W=1920" & set "H=1080" )
if !H! LSS 480 ( set "W=1920" & set "H=1080" )
set /a WPHYS=W
rem Phone video encoders often stop at 2560 wide; scrcpy scales the picture up.
if !W! GTR 2560 ( set /a "H=H*2560/W" & set "W=2560" )
set /a "W=W-W%%8, H=H-H%%8"

rem Without the API: the scaling Windows applied at sign-in.
set /a "WINDPI=WINDPI+0" 2>nul
if !WINDPI! LSS 96 (
    set /a WINDPI=96
    for /f "tokens=3" %%D in ('reg query "HKCU\Control Panel\Desktop" /v LogPixels 2^>nul ^| find "LogPixels"') do set /a WINDPI=%%D
    for /f "tokens=3" %%D in ('reg query "HKCU\Control Panel\Desktop\WindowMetrics" /v AppliedDPI 2^>nul ^| find "AppliedDPI"') do set /a WINDPI=%%D
)
rem The desktop the size Windows is here: Android 160 dpi = Windows 96 dpi = 100 %%,
rem corrected when the phone display was made smaller than the screen.
set /a "SCALE=WINDPI*100/96"
if not defined DPI set /a "DPI=(WINDPI*160*W/WPHYS+48)/96"

rem ---- scrcpy, hidden, logging to a file ----
del "%LOG%" >nul 2>&1
echo Дисплей !W!x!H!, !HZ! Гц, масштаб Windows !SCALE!%%
> "%VBS%" echo CreateObject("Wscript.Shell").Run "cmd /c scrcpy.exe -s %SERIAL% --new-display=!W!x!H!/!DPI! --no-vd-system-decorations --display-ime-policy=local --keyboard=uhid --audio-codec=raw --audio-buffer=40 --shortcut-mod=rctrl --mouse-bind=++++:bhsn --fullscreen --video-bit-rate=!RATE! --video-codec-options=frame-rate=!HZ! --start-app=%PKG% ""--window-title=Arctic Windows"" > ""%LOG%"" 2>&1", 0, false
wscript //nologo "%VBS%"
if errorlevel 1 start "Arctic Windows" /min scrcpy.exe -s %SERIAL% --new-display=!W!x!H!/!DPI! --no-vd-system-decorations --display-ime-policy=local --keyboard=uhid --audio-codec=raw --audio-buffer=40 --shortcut-mod=rctrl --mouse-bind=++++:bhsn --fullscreen --video-bit-rate=!RATE! --video-codec-options=frame-rate=!HZ! --start-app=%PKG%

rem Wait until scrcpy reports the new display.
set "DID="
set /a WAITED=0
:wait_display
timeout /t 1 /nobreak >nul
if exist "%LOG%" for /f "usebackq tokens=2 delims==)" %%D in (`findstr /c:"New display" "%LOG%"`) do set "DID=%%D"
set /a WAITED+=1
if not defined DID if !WAITED! LSS 30 goto wait_display
if not defined DID (
    tasklist /fi "imagename eq scrcpy.exe" | find /i "scrcpy.exe" >nul && goto done
    echo scrcpy не відкрив дисплей.
    if exist "%LOG%" type "%LOG%"
    goto fail_pause
)
:done
if not defined SETUP goto ready
rem The first start after new files makes the system part of C: the window is black meanwhile.
echo Створення диска C:, кілька хвилин. Вікно поки що чорне.
set /a WAITED=0
:wait_setup
timeout /t 3 /nobreak >nul
adb -s %SERIAL% shell -n "run-as %PKG% cat files/session.log 2>/dev/null" > "%TMPF%" 2>nul
findstr /r /c:"^session: .* starting" "%TMPF%" >nul && goto ready
set /a WAITED+=3
if !WAITED! LSS 900 goto wait_setup
set "MSG=Створення диска C: не закінчилося." & goto fail
:ready
echo Готово.
timeout /t 1 /nobreak >nul
exit /b 0

:install_failed
findstr /c:"USER_RESTRICTED" "%TMPF%" >nul && echo Телефон заборонив встановлення через USB. На Xiaomi увімкніть «Встановлення через USB» у параметрах розробника.
echo Не вдалося встановити застосунок:
type "%TMPF%"
goto fail_pause

:prop
set "%2="
for /f "usebackq delims=" %%P in (`adb -s %SERIAL% shell -n getprop %1`) do set "%2=%%P"
exit /b

:setting
set "%3="
for /f "usebackq delims=" %%S in (`adb -s %SERIAL% shell -n settings get %1 %2`) do set "%3=%%S"
exit /b

:fail
echo.
echo !MSG!
echo.
:fail_pause
pause
exit /b 1
