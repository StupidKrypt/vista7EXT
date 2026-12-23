@echo off
rem (Chromium takes no settings address from the command line: Alt+E, G, B opens "About Brave".)
rem Brave's update check after "Reset" in VistaExt: Windows starts the updater and its services
rem by itself, so a reset must set them up again. Network:
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh bravereset tests/vm/cases/brave-update.cmd <vm,...> VistaExtSetup.exe BraveBrowserStandaloneSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "V=%S%\bin\x64\vmui.exe"
set "PF=%ProgramFiles(x86)%"
if "%PF%"=="" set "PF=%ProgramFiles%"
set "U=%PF%\BraveSoftware\Update\BraveUpdate.exe"
set /a OK=0, BAD=0
> "%LOG%" ver
"%V%" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
>> "%LOG%" echo VistaExtSetup: !errorlevel!
call :wait 40
rem downloaded, as a user has it (VistaExt does not watch a CD)
if not exist "%USERPROFILE%\Downloads" md "%USERPROFILE%\Downloads"
copy /y "%S%\BraveBrowserStandaloneSetup.exe" "%USERPROFILE%\Downloads\" >nul
call :wait 15
start "" /wait "%USERPROFILE%\Downloads\BraveBrowserStandaloneSetup.exe" /silent /install
>> "%LOG%" echo Brave's setup: !errorlevel!
call :wait 30
if not exist "%U%" goto end
(echo SHOT installed)>COM1
taskkill /f /im brave.exe >nul 2>&1
taskkill /f /im BraveUpdate.exe >nul 2>&1
call :updater before
"%ProgramFiles%\VistaExt\vxctl.exe" reset --yes >> "%LOG%" 2>&1
>> "%LOG%" echo reset: !errorlevel!
for /l %%n in (1,1,18) do (find /c "scan finished" "%ProgramData%\VistaExt\VistaExt.log" >> "%R%\scans.txt" & call :wait 5)
call :updater after
start "" "%ProgramFiles%\BraveSoftware\Brave-Browser\Application\brave.exe" --no-first-run
"%V%" wait 60 "Brave" >nul
call :wait 10
(echo READY)>COM1
for /l %%n in (1,1,14) do (call :wait 16 & (echo SHOT help%%n)>COM1)
:end
"%V%" list > "%R%\windows.txt" 2>&1
tasklist > "%R%\tasks.txt"
for %%s in (brave bravem BraveElevationService) do sc qc %%s >> "%R%\services.txt" 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\BraveSoftware\Update\Log" "%R%\bravelog\" /e /i /q /y >nul 2>&1
wevtutil qe System /c:60 /rd:true /f:text > "%R%\events-sys.txt" 2>nul
wevtutil qe Application /c:60 /rd:true /f:text > "%R%\events-app.txt" 2>nul
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
rem the updater's own check for an update, and its services, as Windows starts them
:updater
if not exist "%U%" (set /a BAD+=1 & >> "%LOG%" echo FAIL %1: no updater & goto :eof)
start "" "%U%" /ua /installsource scheduler
call :wait 25
tasklist /fi "imagename eq BraveUpdate.exe" >> "%R%\tasks-%1.txt"
(echo SHOT ua-%1)>COM1
for %%s in (brave BraveElevationService) do (
  sc start %%s > "%R%\sc-%1-%%s.txt" 2>&1
  set E=!errorlevel!
  if !E!==0 (set /a OK+=1 & >> "%LOG%" echo ok   %1: service %%s starts) else (set /a BAD+=1 & >> "%LOG%" echo FAIL %1: service %%s: !E!)
)
call :wait 10
(echo SHOT sc-%1)>COM1
taskkill /f /im BraveUpdate.exe >nul 2>&1
sc stop BraveElevationService >nul 2>&1
call :wait 6
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
