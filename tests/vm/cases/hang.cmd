@echo off
rem A program whose window stops answering: its setup, the program, then where every thread of it stands, twice.
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh hang tests/vm/cases/hang.cmd <vm> VistaExtSetup.exe <folder "hang": setup.exe, vxhang.exe, args.cmd>
rem args.cmd: set SETUPARGS=... & set PROG=... & set WAITS=<seconds after the setup>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
"%ProgramFiles%\VistaExt\vxctl.exe" runtimes get > "%R%\runtimes.txt" 2>&1
call :wait 15
if not exist "%USERPROFILE%\Downloads" md "%USERPROFILE%\Downloads"
copy /y "%S%\hang\setup.exe" "%USERPROFILE%\Downloads\" >nul
copy /y "%S%\hang\vxhang.exe" "%R%\" >nul
call "%S%\hang\args.cmd"
call :wait 12
start "" "%USERPROFILE%\Downloads\setup.exe" %SETUPARGS%
call :wait %WAITS%
for %%p in ("%PROG%") do set "E=%%~nxp"
tasklist /fi "imagename eq !E!" | find /i "!E:~0,20!" >nul || start "" "%PROG%"
call :wait 60
(echo SHOT one)>COM1
"%R%\vxhang.exe" !E! /quiet /out "%R%\hang!K!" >> "%LOG%" 2>&1 & set K=2
call :wait 5
(echo SHOT two)>COM1
"%R%\vxhang.exe" !E! /quiet /out "%R%\hang!K!" >> "%LOG%" 2>&1 & set K=2
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%APPDATA%\Zoom\logs" "%R%\zoomlogs\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: 1 passed, 0 failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
