@echo off
rem A program packed with UPX: started as it is (VistaExt on), then registered by hand; what it shows.
rem   vmq.sh upx tests/vm/cases/upx.cmd <vm,...> VistaExtSetup.exe <program.exe>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "UI=%S%\bin\x64\vmui.exe"
set "T=%USERPROFILE%\Downloads"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
call :wait 15
if not exist "%T%" md "%T%"
for %%f in ("%S%\*.exe") do if /i not "%%~nxf"=="VistaExtSetup.exe" if /i not "%%~nxf"=="vxtest.exe" (copy /y "%%f" "%T%\" >nul & set "E=%%~nxf")
call :wait 15
call :run found
"%ProgramFiles%\VistaExt\vxctl.exe" add "%T%\%E%" --ver WIN10 >> "%LOG%" 2>&1
call :run added
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:run
start "" "%T%\%E%"
call :wait 30
(echo SHOT %1)>COM1
call :wait 4
"%UI%" list > "%R%\win-%1.txt" 2>&1
tasklist /nh /fo csv /fi "imagename eq %E%" | find /i "%E%" >nul && (>> "%LOG%" echo ok   %1: it runs) || >> "%LOG%" echo FAIL %1: it is gone
taskkill /f /im "%E%" >nul 2>&1
call :wait 4
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
