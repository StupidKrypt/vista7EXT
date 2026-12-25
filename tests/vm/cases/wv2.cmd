@echo off
rem A WebView2 program (tests/vm/web/wv2/wv2host.c with Microsoft's WebView2Loader.dll) on a runtime
rem set up by vx-webview2-setup.cmd: does the test page do everything, is what runs it in the sandbox,
rem and does the runtime get VistaExt's switches? As an administrator ("admin"), as a normal user
rem ("user"), and as one with the switches that 1.9.0 saved ("old": they began with --no-sandbox).
rem   tests/vm/web/wv2/run.sh <label> <vm,...> <runtime folder> <WebView2Loader.dll>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "V=%S%\bin\x64\vmui.exe"
set "VX=%ProgramFiles%\VistaExt"
set /a OK=0, BAD=0
> "%LOG%" ver
"%V%" res 1280 800 >nul 2>&1
>> "%SystemRoot%\System32\drivers\etc\hosts" echo.
>> "%SystemRoot%\System32\drivers\etc\hosts" echo 10.0.2.2 a.vxtest
>> "%SystemRoot%\System32\drivers\etc\hosts" echo 10.0.2.2 b.vxtest
set "BASE="
for /f "usebackq delims=" %%u in ("%S%\base.txt") do set "BASE=%%u"
for %%v in (6.0 6.1 6.2 6.3) do ver | find " %%v." >nul && set "BASE=!BASE!-%%v"
start "" /wait "%S%\VistaExtSetup.exe" /quiet
>> "%LOG%" echo VistaExtSetup: !errorlevel!
md "%ProgramFiles%\VXT-wv2" 2>nul
copy /y "%S%\wv2host.exe" "%ProgramFiles%\VXT-wv2\" >nul
copy /y "%S%\WebView2Loader.dll" "%ProgramFiles%\VXT-wv2\" >nul
set "WS=%VX%\vx-webview2-setup.cmd"
if not exist "!WS!" set "WS=%VX%\webview2\vx-webview2-setup.cmd"
(echo runtime copying)>COM1
for /d %%d in ("%S%\*") do if exist "%%d\msedgewebview2.exe" call "!WS!" "%%d" x64 >> "%LOG%" 2>&1
"%VX%\vxpatch.exe" /q /webview2 "%ProgramFiles%\VXT-wv2\wv2host.exe" >> "%LOG%" 2>&1
set "K=HKLM\SOFTWARE\VistaExt\WebView2"
reg query "%K%" >> "%LOG%" 2>&1
rem (the page plays a sound by itself: that takes a switch of its own, given like VistaExt's)
set "RT=%VX%\WebView2\x64"
rem With Microsoft's own setup on the CD instead of a runtime folder: the runtime it installs
if exist "%S%\MicrosoftEdgeWebview2Setup.exe" (
    if not exist "%USERPROFILE%\Downloads" md "%USERPROFILE%\Downloads"
    copy /y "%S%\MicrosoftEdgeWebview2Setup.exe" "%USERPROFILE%\Downloads\" >nul
    ping -n 15 127.0.0.1 >nul
    start "" /wait "%USERPROFILE%\Downloads\MicrosoftEdgeWebview2Setup.exe" /silent /install
    >> "%LOG%" echo Microsoft's WebView2 setup: !errorlevel!
    ping -n 40 127.0.0.1 >nul
    for /d %%d in ("%ProgramFiles(x86)%\Microsoft\EdgeWebView\Application\*") do if exist "%%d\msedgewebview2.exe" set "RT=%%d"
    >> "%LOG%" echo the runtime: !RT!
)
set "L=HKLM\SOFTWARE\VistaExt\Layers"
set "A="
for /f "tokens=2*" %%a in ('reg query "%L%" /v "!RT!\\" ^| find "REG_SZ"') do set "A=%%b"
>> "%LOG%" echo the runtime's setting: !A!
reg add "%L%" /v "!RT!\\" /t REG_SZ /d "!A! --autoplay-policy=no-user-gesture-required" /f >nul
call :one admin
call :one user /user
reg add "%K%" /v BrowserArguments /t REG_SZ /d "--no-sandbox --disable-gpu --disable-features=RendererCodeIntegrity" /f >nul
call :one old /user
wevtutil qe Application /c:60 /rd:true /f:text > "%R%\events-app.txt" 2>nul
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b

:one
set "N=%1"
>> "%LOG%" echo ### !N!
md "%SystemDrive%\wv2" 2>nul
icacls "%SystemDrive%\wv2" /grant *S-1-5-32-545:(OI)(CI)F >nul 2>&1
set "O=%SystemDrive%\wv2\out-!N!.txt"
> "%SystemDrive%\wv2\go-!N!.cmd" echo @"%ProgramFiles%\VXT-wv2\wv2host.exe" %2 %SystemDrive%\wv2\!N! !BASE!-!N!/page.html ^> "!O!" 2^>^&1
start "" /b cmd /c "%SystemDrive%\wv2\go-!N!.cmd"
set "T="
for /l %%n in (1,1,40) do if not defined T (
    "%V%" list > "%R%\windows-!N!.txt" 2>nul
    find "VXWEB ALLOK" "%R%\windows-!N!.txt" >nul && set "T=ok"
    find "VXWEB BAD" "%R%\windows-!N!.txt" >nul && set "T=bad"
    if not defined T ping -n 5 127.0.0.1 >nul
)
(echo SHOT !N!)>COM1
"%S%\sbxlist-x64.exe" msedgewebview2.exe > "%R%\kids-!N!.txt" 2>&1
type "!O!" >> "%LOG%"
wmic process where "name='msedgewebview2.exe'" get CommandLine /format:list 2>nul | more > "%R%\cmdlines-!N!.txt"
type "%R%\kids-!N!.txt" >> "%LOG%"
findstr "VXWEB" "%R%\windows-!N!.txt" >> "%LOG%"
if "!T!"=="ok" (call :pass "!N!: the page did everything") else call :fail "!N!: the page did not do everything"
findstr /r /c:" renderer .*box=yes" "%R%\kids-!N!.txt" >nul && (call :pass "!N!: the page is in the sandbox") || call :fail "!N!: the page is not in the sandbox"
rem (what kernelvx adds is not in the process list; the runtime hands this one on to its pages)
findstr /r /c:"type=renderer.*--disable-gpu-compositing" "%R%\cmdlines-!N!.txt" >nul && (call :pass "!N!: the runtime has VistaExt's switches") || call :fail "!N!: the runtime does not have VistaExt's switches"
findstr /c:"no-sandbox" "%R%\cmdlines-!N!.txt" >nul && (call :fail "!N!: a switch against the sandbox") || call :pass "!N!: no switch against the sandbox"
findstr /r /c:" renderer .*box=no" /c:" renderer .*box=part" "%R%\kids-!N!.txt" >nul && call :fail "!N!: a page process is NOT in the sandbox"
ping -n 8 127.0.0.1 >nul
taskkill /f /im wv2host.exe >nul 2>&1
taskkill /f /im msedgewebview2.exe >nul 2>&1
ping -n 5 127.0.0.1 >nul
goto :eof
:pass
set /a OK+=1
>> "%LOG%" echo ok   %~1
goto :eof
:fail
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
