@echo off
rem The hardware test kit against the installer it is delivered with (short: no suite, no repeated part).
rem   vmq.sh kit tests/vm/cases/kit.cmd <vm,...> VistaExtSetup.exe VistaExtTestKit
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 25 127.0.0.1 >nul
set "K=%USERPROFILE%\Desktop\New Folder (2)\VistaExtTestKit"
xcopy "%S%\VistaExtTestKit" "%K%\" /e /i /q /y >nul
ping -n 2 127.0.0.1 >nul
rem (VistaExt's own programs are in the kit: vxrun.exe must never be started through vxrun)
for %%n in (vxrun.exe vxrunc.exe) do reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\%%n" /v Debugger >nul 2>&1 && (call :bad "%%n is to be started through vxrun") || call :ok "%%n is left alone"
call "%K%\RUN-TESTS.cmd" /hours 0 /yes /nosuite /out "%R%\kit" > "%R%\kit-window.txt" 2>&1
set "F="
for /d %%d in ("%R%\kit\VistaExt test *") do set "F=%%d"
if defined F (call :ok "it leaves a results folder") else call :bad "no results folder"
if exist "!F!\SUMMARY.txt" (call :ok "with a summary") else call :bad "no summary"
findstr /i /c:"files compared" "!F!\SUMMARY.txt" >> "%LOG%"
type "!F!\vistaext\files.txt" | findstr "SUMMARY" >> "%LOG%"
>> "%LOG%" echo RESULT: %OKN% passed, %BAD% failed
shutdown /s /t 3 /f
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
goto :eof
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
