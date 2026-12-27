@echo off
rem Claude's own setup (ClaudeSetup.exe, which downloads its .msix), as a user starts it; then Claude's window; then removed.
rem   VX_VM_NET=1 VX_VM_MEM=6144 VX_VM_SMP=6 vmq.sh claudesetup tests/vm/cases/claudesetup.cmd <64-bit vm,...> VistaExtSetup.exe ClaudeSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set OK=0& set BAD=0
taskkill /f /im EOSNotify.exe >nul 2>&1
set "VMUI=%S%\bin\x64\vmui.exe"
"%VMUI%" res 1280 1024 >nul 2>&1
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 15 127.0.0.1 >nul
set "D=%USERPROFILE%\Downloads"
if not exist "%D%" mkdir "%D%"
copy /y "%S%\ClaudeSetup.exe" "%D%\" >nul
set "EXE=%ProgramFiles%\VistaExt Apps\Claude\app\claude.exe"
set VX_TRACE=1
start "" "%S%\bin\x64\dbwin.exe" "%R%\trace.txt" 900
set VX_TRACE=
start "" "%D%\ClaudeSetup.exe"
ping -n 21 127.0.0.1 >nul
(echo SHOT setup1)>COM1
for /l %%n in (1,1,40) do if not exist "%EXE%" (
    ping -n 16 127.0.0.1 >nul
    if %%n==8 (echo SHOT setup2)>COM1
    if %%n==20 (echo SHOT setup3)>COM1
)
if exist "%EXE%" (call :good "Claude's setup installed it") else call :bad "Claude's setup installed it"
ping -n 91 127.0.0.1 >nul
taskkill /f /im EOSNotify.exe >nul 2>&1
(echo SHOT after)>COM1
ping -n 4 127.0.0.1 >nul
"%VMUI%" list > "%R%\windows.txt" 2>&1
tasklist > "%R%\tasks.txt"
findstr /i /b "claude.exe" "%R%\tasks.txt" >nul
if errorlevel 1 (call :bad "the setup started Claude") else call :good "the setup started Claude"
find /i "ClaudeSetup" "%R%\tasks.txt" >nul
if errorlevel 1 (call :good "the setup has ended") else call :bad "the setup has ended"
findstr /i "Chrome_WidgetWin" "%R%\windows.txt" | findstr /i "Claude" >nul
if errorlevel 1 (call :bad "Claude has a window") else call :good "Claude has a window"
reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VistaExt.Claude" > "%R%\entry.txt" 2>&1
for /r "%LOCALAPPDATA%" %%f in (ClaudeSetup*.log) do if exist "%%f" copy /y "%%f" "%R%\" >nul
for /r "%APPDATA%" %%f in (ClaudeSetup*.log) do if exist "%%f" copy /y "%%f" "%R%\" >nul
if exist "%ProgramData%\VistaExt" xcopy "%ProgramData%\VistaExt\*.log" "%R%\vx\" /i /y /q >nul 2>&1
xcopy "%LOCALAPPDATA%\VistaExt\*.log" "%R%\vx\" /i /y /q >nul 2>&1
>> "%LOG%" echo RESULT: %OK% passed, %BAD% failed
(echo done)>COM1
shutdown /s /t 3 /f
exit /b 0
:good
set /a OK+=1
>> "%LOG%" echo   ok    %~1
goto :eof
:bad
set /a BAD+=1
>> "%LOG%" echo   FAIL  %~1
goto :eof
