@echo off
setlocal EnableExtensions EnableDelayedExpansion
set T=%TEMP%\cmdtest
set /a OK=0, BAD=0, L=0
rd /s /q "%T%" 2>nul
md "%T%\a\b" & cd /d "%T%"
echo one> a\1.txt & echo two> a\b\2.txt
call :t copy copy /y a\1.txt c.txt
call :t xcopy xcopy a x1 /e /i /y /q
call :t robocopy robocopy a r1 /e /njh /njs
if exist r1\b\2.txt (call :ok robocopy-files) else call :bad robocopy-files
robocopy a r2 *.txt /mir /r:0 /w:0 /np /nfl /ndl >nul & if exist r2\b\2.txt (call :ok robocopy-mir) else call :bad robocopy-mir
call :t move move /y c.txt d.txt
call :t ren ren d.txt e.txt
call :t del del /q e.txt
call :t dir-s dir /s /b a
call :t tree tree /f a
call :t attrib attrib +r a\1.txt
attrib -r a\1.txt
call :t type type a\1.txt
call :t find find "one" a\1.txt
call :t findstr findstr /s /i /c:"TWO" *.txt
call :t findstr-r findstr /r /n "^o.e [x-z]" a\1.txt
call :t fc fc a\1.txt x1\1.txt
call :t comp comp /m a\1.txt x1\1.txt
call :t sort sort a\1.txt
call :t more "more < a\1.txt"
call :t where where cmd.exe
call :t whoami whoami
call :t hostname hostname
call :t ipconfig ipconfig
call :t netstat netstat -an
call :t tasklist tasklist
call :t systeminfo systeminfo
call :t reg reg query HKCU\Environment
call :t setx setx ARCTIC_TEST 1
call :t tar-c tar -czf a.tgz a
call :t tar-t tar -tzf a.tgz
call :t busybox busybox grep -r one a
call :t sh sh -c "echo $((6*7)) | grep 42"
call :t net net start
call :t certutil certutil -hashfile a\1.txt SHA256
call :t vol vol c:
call :t forfiles forfiles /p a /m *.txt /c "cmd /c echo @file"
call :t takeown takeown /?
call :t icacls icacls a
call :t curl curl -sI https://example.com
call :t tar tar --version
call :t nslookup nslookup google.com
call :t tracert tracert -h 1 -w 500 192.168.0.1
call :t getmac getmac
call :t route route print
(echo hi|clip) && (call :ok clip) || call :bad clip
call :t schtasks schtasks /query
call :t wmic wmic os get caption
call :t ssh ssh -V
call :t mode mode con
call :t replace replace /?
call :t taskkill taskkill /?
call :t shutdown shutdown /?
echo WScript.Echo "vbs " ^& (2+3) > s.vbs
call :t cscript cscript //nologo s.vbs
(echo Set f = CreateObject^("Scripting.FileSystemObject"^) & echo f.CreateTextFile^("v.txt"^).WriteLine "x" & echo Set s = CreateObject^("WScript.Shell"^) & echo WScript.Echo s.ExpandEnvironmentStrings^("%%USERNAME%%"^) ^& s.Run^("cmd /c exit 7",0,True^)) > o.vbs
call :t vbs-fso cscript //nologo o.vbs
if exist v.txt (call :ok vbs-file) else call :bad vbs-file
(echo WScript.Echo^("js " + [1,2,3].join^("-"^)^);) > j.js
call :t jscript cscript //nologo j.js
for /f "tokens=1,2 delims=," %%a in ("x,y") do if "%%b"=="y" (call :ok for-f) else call :bad for-f
set S=hello world & if "!S:~0,5!"=="hello" (call :ok substr) else call :bad substr
set /a N=(5*7)%%4 & if !N!==3 (call :ok set-a) else call :bad set-a
for /l %%i in (1,1,3) do set /a L+=%%i
if !L!==6 (call :ok for-l) else call :bad for-l
echo a.b| findstr /c:"a.b" >nul && (call :ok pipe) || call :bad pipe
if /i "ABC"=="abc" (call :ok if-i) else call :bad if-i
pushd a & popd & if /i "!CD!"=="%T%" (call :ok pushd) else call :bad pushd
setx ARCTIC_TEST "one two" >nul & reg query HKCU\Environment /v ARCTIC_TEST | findstr /c:"one two" >nul && (call :ok setx) || call :bad setx
reg delete HKCU\Environment /v ARCTIC_TEST /f >nul
<nul set /p "=abc"> hash.txt
certutil -hashfile hash.txt SHA256 | findstr ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad >nul && (call :ok certutil-hash) || call :bad certutil-hash
certutil -f -encode hash.txt hash.b64 >nul & certutil -f -decode hash.b64 hash.out >nul & fc /b hash.txt hash.out >nul && (call :ok certutil-base64) || call :bad certutil-base64
shutdown /s /t 60 & shutdown /a && (call :ok shutdown-abort) || call :bad shutdown-abort
cd /d %TEMP% & rd /s /q "%T%"
echo ===== ok !OK!, bad !BAD!
exit /b !BAD!
:t
set NAME=%1
set "LINE="
:arg
shift
if not "%~1"=="" (if defined LINE (set LINE=!LINE! %1) else set LINE=%1) & goto arg
cmd /c !LINE! > "%TEMP%\t.out" 2>&1 < nul
set RC=!ERRORLEVEL!
if %NAME%==robocopy if !RC! LSS 8 set RC=0
if !RC!==0 (call :ok %NAME%) else (call :bad %NAME% !RC! & for /f "usebackq delims=" %%l in ("%TEMP%\t.out") do @echo       %%l& goto :eof)
goto :eof
:ok
set /a OK+=1
echo ok    %*
goto :eof
:bad
set /a BAD+=1
echo BAD   %*
goto :eof
