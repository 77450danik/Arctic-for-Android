@echo off
setlocal EnableDelayedExpansion
set T=%TEMP%\rctest
rd /s /q "%T%" 2>nul
md "%T%\a\b\empty" & cd /d "%T%"
echo one>a\1.txt
echo two>a\b\2.txt
echo log>a\b\3.log
set OK=0& set BAD=0
robocopy a r1 /e /np >nul & call :is copied !ERRORLEVEL! 1
if exist r1\b\empty\ (call :is empty-dir 0 0) else call :is empty-dir 1 0
robocopy a r1 /e >nul & call :is nothing-new !ERRORLEVEL! 0
echo extra>r1\x.txt
robocopy a r1 /e >nul & call :is extra !ERRORLEVEL! 2
robocopy a r1 /mir >nul
if exist r1\x.txt (call :is mirror 1 0) else call :is mirror 0 0
robocopy a r2 *.txt /s /xd b >nul
if exist r2\1.txt if not exist r2\b (call :is xd 0 0) else call :is xd 1 0
robocopy a r3 /s /xf *.log >nul
if exist r3\b\2.txt if not exist r3\b\3.log (call :is xf 0 0) else call :is xf 1 0
robocopy a r4 /e /l >nul
if exist r4 (call :is list 1 0) else call :is list 0 0
robocopy nowhere r5 /r:0 /w:0 >nul & call :is no-source !ERRORLEVEL! 16
robocopy r3 r6 /move /s >nul
if exist r6\b\2.txt if not exist r3\1.txt (call :is move 0 0) else call :is move 1 0
robocopy a r7 /e /log:r.log >nul & findstr /c:"Files :" r.log >nul && (call :is log 0 0) || call :is log 1 0
cd /d %TEMP% & rd /s /q "%T%"
echo ===== ok %OK%, bad %BAD%
exit /b %BAD%
:is
if %2==%3 (set /a OK+=1 >nul) else (set /a BAD+=1 >nul & echo BAD   %1: %2, not %3)
goto :eof
