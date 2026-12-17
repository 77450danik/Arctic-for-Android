@echo off
setlocal EnableExtensions EnableDelayedExpansion
chcp 65001 >nul
title Arctic Desktop

rem Arctic Desktop: installs the app on the phone connected over adb, turns on what it
rem needs and opens a full-screen desktop on a new scrcpy display.
rem Optional arguments: [serial] [WIDTHxHEIGHT] [dpi]

set "ROOT=%~dp0"
set "BIN=%ROOT%scrcpy"
set "APK=..\Arctic.apk"
set "PKG=com.arctic.windows"
set "SVC=com.arctic.windows/com.arctic.desktop.DesktopService"
set "SERIAL=%~1"
set "SIZE=%~2"
set "DPI=%~3"
set "TMPF=%TEMP%\arctic-desktop.tmp"
set "LOG=%TEMP%\arctic-desktop-scrcpy.log"
set "VBS=%TEMP%\arctic-desktop-run.vbs"

if not exist "%BIN%\adb.exe" ( set "MSG=Немає папки scrcpy поруч із цим файлом." & goto fail )
for %%F in (Arctic.apk windows.build) do if not exist "%ROOT%%%F" ( set "MSG=Немає %%F поруч із цим файлом." & goto fail )
cd /d "%BIN%"
set "PATH=%BIN%;%PATH%"

echo.
echo   Arctic Desktop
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
ping -n 3 127.0.0.1 >nul
set /a WAITED+=2
if !WAITED! GEQ 180 ( set "MSG=Телефон не знайдено." & goto fail )
goto wait_dev

:pick_dev
if !COUNT! EQU 1 ( set "SERIAL=!DEV1!" & goto have_serial )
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
call :prop ro.product.model MODEL
call :prop ro.build.version.release REL
call :prop ro.build.version.sdk SDK
if not defined SDK set "SDK=0"
echo !MODEL!, Android !REL!
if !SDK! LSS 30 ( set "MSG=Потрібен Android 11 або новіший." & goto fail )

rem ---- app: install when missing or different from Arctic.apk (its SHA-256 is in windows.build) ----
rem The same app holds the Windows desktop with its registry: never uninstall it here.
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
    rem The app this desktop had of its own before.
    adb -s %SERIAL% uninstall com.arctic.desktop >nul 2>&1
)

rem ---- permissions and settings ----
adb -s %SERIAL% shell -n pm grant %PKG% android.permission.WRITE_SECURE_SETTINGS > "%TMPF%" 2>&1
findstr /i "exception" "%TMPF%" >nul && echo Немає дозволу WRITE_SECURE_SETTINGS. На Xiaomi увімкніть «Налагодження USB ^(параметри безпеки^)».
adb -s %SERIAL% shell -n appops set %PKG% WRITE_SETTINGS allow >nul 2>&1
adb -s %SERIAL% shell -n appops set %PKG% ACCESS_RESTRICTED_SETTINGS allow >nul 2>&1
adb -s %SERIAL% shell -n cmd notification allow_dnd %PKG% >nul 2>&1

call :setting secure enabled_accessibility_services CUR
if not defined CUR set "CUR=null"
if "!CUR:%PKG%=!"=="!CUR!" (
    if "!CUR!"=="null" ( set "NEW=%SVC%" ) else ( set "NEW=!CUR!:%SVC%" )
    adb -s %SERIAL% shell -n settings put secure enabled_accessibility_services !NEW! >nul 2>&1
)
adb -s %SERIAL% shell -n settings put secure accessibility_enabled 1 >nul 2>&1
call :setting secure enabled_accessibility_services CUR
if not defined CUR set "CUR=null"
if "!CUR:%PKG%=!"=="!CUR!" echo Службу не ввімкнено. Увімкніть: Налаштування, Спеціальні можливості, Arctic.

call :setting global enable_freeform_support FF
if not "!FF!"=="1" (
    adb -s %SERIAL% shell -n settings put global enable_freeform_support 1 >nul 2>&1
    echo Вікна довільної форми ввімкнено. Якщо застосунки відкриваються на весь екран, перезавантажте телефон один раз.
)
adb -s %SERIAL% shell -n settings put global force_resizable_activities 1 >nul 2>&1
rem scrcpy types through a real (UHID) keyboard: no on-screen keyboard while it is there.
adb -s %SERIAL% shell -n settings put secure show_ime_with_hard_keyboard 0 >nul 2>&1

rem Shell-side helper (Alt+Shift language, window management); the one from an older APK
rem is replaced. It quits when scrcpy is gone.
adb -s %SERIAL% shell -n "pkill -f '^app_process / com.arctic.desktop.ShellHelper'; CLASSPATH=$(pm path %PKG% | cut -d: -f2) nohup app_process / com.arctic.desktop.ShellHelper >/dev/null 2>&1 &" >nul 2>&1

rem ---- display size and density: this PC's screen and Windows scaling ----
rem One PowerShell command (execution policy does not apply to -Command): pixels and effective
rem DPI of the primary monitor, per monitor as Windows scales it.
set "W="
set "H="
set "WINDPI="
powershell -NoProfile -Command "$q=[char]34; $s='[DllImport('+$q+'user32.dll'+$q+')] public static extern bool SetProcessDpiAwarenessContext(IntPtr c); [DllImport('+$q+'user32.dll'+$q+')] public static extern int GetSystemMetrics(int i); [DllImport('+$q+'user32.dll'+$q+')] public static extern IntPtr MonitorFromPoint(long p, int f); [DllImport('+$q+'shcore.dll'+$q+')] public static extern int GetDpiForMonitor(IntPtr m, int t, out uint x, out uint y);'; $x=0; $y=0; try { Add-Type -Namespace Arctic -Name Dpi -MemberDefinition $s; [void][Arctic.Dpi]::SetProcessDpiAwarenessContext([IntPtr](-4)); [void][Arctic.Dpi]::GetDpiForMonitor([Arctic.Dpi]::MonitorFromPoint(0,1),0,[ref]$x,[ref]$y); '' + [Arctic.Dpi]::GetSystemMetrics(0) + ' ' + [Arctic.Dpi]::GetSystemMetrics(1) + ' ' + $x } catch {}" > "%TMPF%" 2>nul
for /f "usebackq tokens=1,2,3" %%A in ("%TMPF%") do ( set "W=%%A" & set "H=%%B" & set "WINDPI=%%C" )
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
rem The desktop the size Windows is: Android 160 dpi = Windows 96 dpi = 100 %%,
rem corrected when the phone display was made smaller than the screen.
set /a "SCALE=WINDPI*100/96"
if not defined DPI set /a "DPI=(WINDPI*160*W/WPHYS+48)/96"

rem ---- scrcpy, hidden, logging to a file ----
del "%LOG%" >nul 2>&1
echo Дисплей !W!x!H!, !DPI! dpi, масштаб Windows !SCALE!%%
> "%VBS%" echo CreateObject("Wscript.Shell").Run "cmd /c scrcpy.exe -s %SERIAL% --new-display=!W!x!H!/!DPI! --no-vd-system-decorations --display-ime-policy=local --keyboard=uhid --no-audio --shortcut-mod=rctrl --mouse-bind=++++:bhsn --fullscreen ""--window-title=Arctic Desktop"" > ""%LOG%"" 2>&1", 0, false
wscript //nologo "%VBS%"
if errorlevel 1 start "Arctic Desktop" /min scrcpy.exe -s %SERIAL% --new-display=!W!x!H!/!DPI! --no-vd-system-decorations --display-ime-policy=local --keyboard=uhid --shortcut-mod=rctrl --mouse-bind=++++:bhsn --fullscreen

rem Wait until scrcpy reports the new display.
set "DID="
for /l %%I in (1,1,30) do if not defined DID (
    ping -n 2 127.0.0.1 >nul
    if exist "%LOG%" for /f "usebackq tokens=2 delims==)" %%D in (`findstr /c:"New display" "%LOG%"`) do set "DID=%%D"
)
if not defined DID (
    tasklist /fi "imagename eq scrcpy.exe" | find /i "scrcpy.exe" >nul && goto done
    echo scrcpy не відкрив дисплей.
    if exist "%LOG%" type "%LOG%"
    goto fail_pause
)
:done
echo Готово.
ping -n 2 127.0.0.1 >nul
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
