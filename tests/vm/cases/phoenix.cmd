@echo off
rem Discord's Phoenix client (its folder phoenix-<version>, beside Discord's data, which is not needed) up to its sign-in
rem window. Nobody signs in. The network must be there:
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh phoenix tests/vm/cases/phoenix.cmd vista64,win7x64 <folder with phoenix\Discord.exe> out/dist/VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "B=%CDR%\vxvm\bin\x64"
set "VX=%ProgramFiles%\VistaExt"
set /a OK=0, BAD=0
ver > "%LOG%"
for %%x in (sidebar.exe sipnotify.exe EOSNotify.exe) do taskkill /f /im %%x >nul 2>&1
"%B%\vmui.exe" res 1280 1024 >> "%LOG%" 2>&1
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
call :say "VistaExtSetup.exe /quiet: exit code !errorlevel!"
set "A=%LOCALAPPDATA%\Discord\phoenix"
xcopy "%CDR%\vxvm\phoenix" "%A%\" /e /i /q /y >nul
ver | find "6.0." >nul && (
    "%VX%\vxctl.exe" runtimes get > "%R%\runtimes.txt" 2>&1
    call :say "vxctl runtimes get: exit code !errorlevel!"
)
"%VX%\vxctl.exe" add "%A%\Discord.exe" > "%R%\add.txt" 2>&1
ping -n 21 127.0.0.1 >nul
"%VX%\vxctl.exe" list > "%R%\vxlist.txt" 2>&1
"%VX%\vxpatch.exe" /check "%A%\Discord.exe" > "%R%\check.txt" 2>&1
set VX_TRACE=1
cd /d "%A%"
start "" cmd /c "Discord.exe > %R%\out.txt 2>&1 & call echo exit code %%^errorlevel%% >> %R%\out.txt"
"%B%\vmui.exe" wait 60 "Discord"
if errorlevel 1 call :bad "no window of Discord"
ping -n 31 127.0.0.1 >nul
2>nul >COM1 echo SHOT phoenix
ping -n 6 127.0.0.1 >nul
"%B%\vmui.exe" list > "%R%\windows.txt" 2>&1
tasklist > "%R%\tasks.txt"
find "couldn't" "%R%\windows.txt" >nul && call :bad "Discord says that it could not start"
tasklist | find /i "Discord.exe" >nul && (if !BAD!==0 call :good "Discord runs 35 seconds later, with its window") || call :bad "Discord has ended"
taskkill /f /im Discord.exe >nul 2>&1
xcopy "%APPDATA%\discord\logs" "%R%\dlogs\" /e /i /q /y >nul 2>&1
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
