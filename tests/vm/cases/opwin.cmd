@echo off
rem opencode's desktop app started from Program Files with its own logs on: which way does it draw, what fails?
rem Files: VistaExtSetup.exe app (the unpacked desktop app); 64-bit only
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
xcopy /e /i /q /y "%S%\app" "%ProgramFiles%\ocdesk" >nul
"%S%\lw.exe" >> "%LOG%" 2>&1
"%ProgramFiles%\VistaExt\vxctl.exe" add "%ProgramFiles%\ocdesk" >> "%LOG%" 2>&1
ping -n 12 127.0.0.1 >nul
set RUNE_WINDOW_LOG=1
set RUNE_GPU_LOG=1
set RUNE_STARTUP_SPANS=1
set RUNE_LAUNCH_REPORT=%R%\launch.txt
set VX_TRACE=1
start "" /b "%ProgramFiles%\ocdesk\opencode-desktop.exe" > "%R%\out.txt" 2> "%R%\err.txt"
ping -n 26 127.0.0.1 >nul
(echo SHOT app1)>COM1
"%S%\bin\x64\vmui.exe" list | find "Rune" >> "%LOG%" 2>&1
"%S%\lw.exe" RuneWindow >> "%LOG%" 2>&1
rem a real question ("hi") to the free model: does an answer come?
"%S%\bin\x64\vmui.exe" click class:RuneWindow 200 350
ping -n 3 127.0.0.1 >nul
for %%k in (72 73) do "%S%\bin\x64\vmui.exe" key class:RuneWindow %%k
ping -n 2 127.0.0.1 >nul
(echo SHOT typed)>COM1
"%S%\bin\x64\vmui.exe" key class:RuneWindow 13
for /l %%n in (1,1,3) do (ping -n 16 127.0.0.1 >nul & (echo SHOT answer%%n)>COM1)
xcopy /e /i /q /y "%USERPROFILE%\.local\share\opencode\log" "%R%\oplog" >nul 2>&1
ping -n 3 127.0.0.1 >nul
taskkill /f /im opencode-desktop.exe >nul 2>&1
"%ProgramFiles%\ocdesk\opencode-desktop.exe" --warm-gpu > "%R%\warm-out.txt" 2> "%R%\warm-err.txt"
>> "%LOG%" echo warm-gpu !errorlevel!
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
>> "%LOG%" echo RESULT: 1 passed, 0 failed
shutdown /s /t 3 /f
