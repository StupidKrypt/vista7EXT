@echo off
rem OBS Studio (current official release, portable folder) on this Windows with VistaExt:
rem starts, shows its main window, records a scene (colour, text, display, a window) for
rem 20 seconds in software. tests/obs/run.sh prepares the CD and checks the recording.
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "VX=%ProgramFiles%\VistaExt"
set "B=%CDR%\vxvm\bin\x64"
set /a OK=0, BAD=0
ver > "%LOG%"
for %%x in (sidebar.exe sipnotify.exe EOSNotify.exe) do taskkill /f /im %%x >nul 2>&1
"%B%\vmui.exe" res 1280 1024 >> "%LOG%" 2>&1
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
call :say "VistaExtSetup.exe /quiet: exit code !errorlevel!"
set "A=%ProgramFiles%\obs-studio"
xcopy "%CDR%\vxvm\obs" "%A%\" /e /i /q /y >nul
if exist "%CDR%\vxvm\VC_redist.x64.exe" (
    start "" /wait "%CDR%\vxvm\VC_redist.x64.exe" /install /quiet /norestart
    call :say "VC_redist.x64.exe: exit code !errorlevel!"
)
ver | find "6.0." >nul && (
    "%VX%\vxctl.exe" runtimes get > "%R%\runtimes.txt" 2>&1
    call :say "vxctl runtimes get: exit code !errorlevel!"
)
rem as long as a person needs from the setup to the first start
ping -n 41 127.0.0.1 >nul
"%VX%\vxctl.exe" list > "%R%\vxlist.txt" 2>&1
start "" "%CDR%\vxvm\chromewin.exe"
mkdir C:\rec
cd /d "%A%\bin\64bit"
start "" obs64.exe --portable --multi --startrecording --disable-shutdown-check
"%B%\vmui.exe" wait 90 "OBS 33"
if errorlevel 1 (call :bad "OBS's main window did not come") else call :good "OBS's main window is there"
ping -n 21 127.0.0.1 >nul
2>nul >COM1 echo SHOT obs
ping -n 6 127.0.0.1 >nul
"%B%\vmui.exe" list > "%R%\windows.txt" 2>&1
tasklist > "%R%\tasks.txt"
tasklist | find /i "obs64.exe" >nul && (call :good "OBS runs 25 seconds later") || call :bad "OBS has ended"
tasklist | find /i "obs-browser-page" >nul && call :say "(its browser processes run)"
"%B%\vmui.exe" close "OBS 33"
"%B%\vmui.exe" gone 60 "OBS 33"
if errorlevel 1 (call :bad "OBS does not end") else call :good "OBS ends when its window is closed"
ping -n 9 127.0.0.1 >nul
if exist C:\rec\test.mkv (call :good "a recording is there") else call :bad "no recording"
copy /y C:\rec\test.mkv "%R%\test.mkv" >nul 2>&1
xcopy "%A%\config\obs-studio\logs" "%R%\obslogs\" /e /i /q /y >nul 2>&1
xcopy "%A%\config\obs-studio\crashes" "%R%\obscrashes\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
copy /y "%ProgramData%\VistaExt\VistaExt.log" "%R%\" >nul 2>&1
wevtutil qe Application /c:30 /rd:true /f:text > "%R%\events-app.txt" 2>nul
call :say "RESULT: !OK! passed, !BAD! failed"
(echo done)>COM1
shutdown /s /t 5 /f
exit /b 0

:good
set /a OK+=1
call :say "PASS: %~1"
goto :eof
:bad
set /a BAD+=1
2>nul >COM1 echo SHOT failed-!BAD!
call :say "FAIL: %~1"
goto :eof
:say
>> "%LOG%" echo %~1
2>nul >COM1 echo %~1
goto :eof
