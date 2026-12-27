@echo off
rem opencode's desktop app opened again: after closing it, after ending only its window's program, after ending all of it.
rem Who has its server's port (28894) each time? Files: VistaExtSetup.exe opdesk.exe, VX_VM_NET=1 VX_VM_MEM=4096; 64-bit only
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "UI=%S%\bin\x64\vmui.exe"
> "%LOG%" ver
set /a OK=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
md "%USERPROFILE%\Downloads" 2>nul
copy /y "%S%\opdesk.exe" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe" >nul
ping -n 6 127.0.0.1 >nul
start "" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe"
ping -n 9 127.0.0.1 >nul
"%UI%" key "OpenCode Setup" 13 >> "%LOG%" 2>&1
ping -n 31 127.0.0.1 >nul
(echo SHOT installed)>COM1
"%UI%" key "OpenCode Setup" 13 >> "%LOG%" 2>&1
ping -n 61 127.0.0.1 >nul
set "APP="
for /f "delims=" %%f in ('dir /b /s "%LOCALAPPDATA%\opencode-desktop.exe" "%ProgramFiles%\opencode-desktop.exe" 2^>nul') do set "APP=%%f"
>> "%LOG%" echo app: !APP!
call :state 1-first
taskkill /im opencode-desktop.exe >> "%LOG%" 2>&1
ping -n 11 127.0.0.1 >nul
call :state 2-closed
start "" "!APP!"
ping -n 46 127.0.0.1 >nul
call :state 3-again
taskkill /f /im opencode-desktop.exe >> "%LOG%" 2>&1
ping -n 6 127.0.0.1 >nul
call :state 4-ended
start "" "!APP!"
ping -n 46 127.0.0.1 >nul
call :state 5-again
taskkill /f /im opencode-desktop.exe >> "%LOG%" 2>&1
taskkill /f /im opencode-cli.exe >> "%LOG%" 2>&1
taskkill /f /im opencode.exe >> "%LOG%" 2>&1
ping -n 4 127.0.0.1 >nul
call :state 6-allended
start "" "!APP!"
ping -n 46 127.0.0.1 >nul
call :state 7-again
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
xcopy /e /i /q /y "%USERPROFILE%\.local\share\opencode\log" "%R%\oplog" >nul 2>&1
xcopy /e /i /q /y "%USERPROFILE%\.local\state\opencode" "%R%\opstate" >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
goto :eof
:state
(echo SHOT %1)>COM1
ping -n 3 127.0.0.1 >nul
>> "%LOG%" echo ==== %1
netstat -ano | find ":28894" >> "%LOG%"
wmic process get ProcessId,ParentProcessId,CommandLine /format:csv 2>nul | findstr /i "opencode conhost cmd.exe" >> "%LOG%"
type "%USERPROFILE%\.local\state\opencode\service.json" >> "%LOG%" 2>&1
>> "%LOG%" echo.
goto :eof
