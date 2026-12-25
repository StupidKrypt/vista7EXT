@echo off
rem Firefox with its own sandbox on: do pages load, and are its children in it?
rem   tests/gecko/run.sh          (builds sbxlist)
rem   tests/vm/case.sh gecko vista64,win7x64,win8x64,win81x64 out/dist/VistaExtSetup.exe ^
rem       out/apps/x/firefox/core out/test/gecko/sbxlist-x64.exe
rem (32-bit Windows needs a 32-bit Firefox folder named "core" and sbxlist-x86.exe.)
rem Six checks. The page's script writes "SCRIPT RAN 42" on green; the pictures are
rem kept (page-*.png, also a video page's), look at them. sandbox-*.log is Gecko's own log.
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
if not defined R (
    (echo no results disk)>COM1
    shutdown /s /t 5 /f
    exit /b 1
)
set "LOG=%R%\results.txt"
set "VX=%ProgramFiles%\VistaExt"
set "FF=%ProgramFiles%\VXT-firefox"
set "W=%SystemDrive%\vxgecko"
set /a OK=0, BAD=0
mkdir "%W%" 2>nul
> "%LOG%" echo Firefox with its sandbox on
ver >> "%LOG%"
set "LIST="
for %%x in (sbxlist-x64.exe sbxlist-x86.exe) do if exist "%CDR%\vxvm\%%x" (copy /y "%CDR%\vxvm\%%x" "%W%\sbxlist.exe" >nul & set "LIST=%W%\sbxlist.exe")
rem none of the switches that turn its sandbox off may come from outside
for /f "tokens=1 delims==" %%v in ('set MOZ_ 2^>nul') do set "%%v="

start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
call :say "VistaExtSetup.exe /quiet: exit code !errorlevel!"
xcopy "%CDR%\vxvm\core" "%FF%\" /e /i /q /y >nul
mkdir "%FF%\distribution" 2>nul
rem (these test machines only: no first-run questions, see tests/vm/video.cmd)
> "%FF%\distribution\policies.json" echo {"policies": {"SkipTermsOfUse": true, "DontCheckDefaultBrowser": true, "OverrideFirstRunPage": ""}}
rem the service sets it up by itself; at most three minutes
for /l %%n in (1,1,18) do (
    "%VX%\vxctl.exe" list 2>nul | find /i "VXT-firefox" >nul || ping -n 11 127.0.0.1 >nul
)
"%VX%\vxctl.exe" list > "%R%\vxlist.txt" 2>&1

> "%W%\page.html" echo ^<!doctype html^>^<title^>t^</title^>^<body style="background:#0a0"^>^<h1 id=h^>no script^</h1^>^<script^>document.getElementById('h').textContent='SCRIPT RAN '+(6*7)^</script^>
set "MOZ_LOG=sync,SandboxBroker:5"

call :say "### 1. a page, without a window: three times"
for /l %%n in (1,1,3) do (
    set "MOZ_LOG_FILE=%R%\sandbox-%%n.log"
    mkdir "%W%\p%%n" 2>nul
    del "%W%\page-%%n.png" 2>nul
    start "" /b "%FF%\firefox.exe" --headless --no-remote --profile "%W%\p%%n" --window-size 400,200 --screenshot "%W%\page-%%n.png" "file:///%SystemDrive%/vxgecko/page.html"
    for /l %%w in (1,1,12) do if not exist "%W%\page-%%n.png" ping -n 6 127.0.0.1 >nul
    if exist "%W%\page-%%n.png" (copy /y "%W%\page-%%n.png" "%R%\" >nul & call :pass "page %%n was drawn") else call :fail "page %%n: no picture after a minute"
    taskkill /f /im firefox.exe >nul 2>&1
    ping -n 4 127.0.0.1 >nul
)

call :say "### 2. in a window for five minutes; its children while it runs"
set "MOZ_LOG_FILE=%R%\sandbox-window.log"
mkdir "%W%\pw" 2>nul
start "" "%FF%\firefox.exe" --no-remote --profile "%W%\pw" "file:///%SystemDrive%/vxgecko/page.html"
ping -n 61 127.0.0.1 >nul
2>nul >COM1 echo SHOT firefox-1min
if defined LIST (
    "%LIST%" firefox.exe >> "%LOG%"
    set "N=!errorlevel!"
    if "!N!"=="0" (call :fail "no child is in the sandbox") else if "!N!"=="100" (call :fail "sbxlist failed") else call :pass "!N! children are in the sandbox"
)
ping -n 241 127.0.0.1 >nul
2>nul >COM1 echo SHOT firefox-5min
tasklist /fi "imagename eq firefox.exe" | find /i "firefox.exe" >nul && (call :pass "still runs after five minutes") || call :fail "Firefox ended"
rem Gecko says so itself: 0 of the children it made could not be started
findstr /c:"to SpawnTarget" "%R%\sandbox-*.log*" >> "%LOG%" 2>nul && (call :fail "a sandboxed child could not be started (above)") || call :pass "every sandboxed child was started"
findstr /c:"Win32k Lockdown State" "%R%\sandbox-window.log*" >> "%LOG%" 2>nul
taskkill /f /im firefox.exe >nul 2>&1

xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
wevtutil qe Application /c:80 /rd:true /f:text > "%R%\events-app.txt" 2>nul
call :say "RESULT: !OK! passed, !BAD! failed"
(echo done)>COM1
shutdown /s /t 5 /f
exit /b 0

:pass
set /a OK+=1
call :say "  ok   %~1"
goto :eof
:fail
set /a BAD+=1
call :say "  FAIL %~1"
goto :eof
:say
>> "%LOG%" echo %~1
(echo %~1)>COM1
goto :eof
