@echo off
rem Multi Theft Auto 1.5.7, its makers' last version for XP and Vista: installed and started, first without VistaExt, then with it
rem installed (it leaves the game alone). No game of GTA is here, so the test ends where MTA asks for it.
rem   vmq.sh mta157 tests/vm/cases/mta157.cmd vista32,vista64 VistaExtSetup.exe mtasa_xp-1.5.7.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set "UI=%S%\bin\x86\vmui.exe"
"%UI%" res 1280 1024 >nul 2>&1
taskkill /f /im EOSNotify.exe >nul 2>&1
md C:\dl & copy "%S%\mtasa_xp-1.5.7.exe" C:\dl >nul
start "" C:\dl\mtasa_xp-1.5.7.exe /S
set "X="
for /l %%n in (1,1,30) do if not defined X (
  ping -n 5 127.0.0.1 >nul
  rem "A valid Windows version of Grand Theft Auto: San Andreas was not detected. However installation will continue"
  "%UI%" key "MTA:SA v1.5.7" 13 >nul 2>&1
  for %%d in ("%ProgramFiles%" "%ProgramFiles(x86)%" C:\Games) do for /d %%m in ("%%~d\MTA San Andreas*") do if exist "%%~m\Multi Theft Auto.exe" set "X=%%~m"
)
for /l %%n in (1,1,6) do (ping -n 4 127.0.0.1 >nul & "%UI%" key "MTA:SA v1.5.7" 13 >nul 2>&1)
"%UI%" list > "%R%\setup.txt" 2>&1
(echo SHOT 1-setup)>COM1
>> "%LOG%" echo installed: !X!
if not defined X (
  taskkill /f /im mtasa_xp-1.5.7.exe >nul 2>&1
  >> "%LOG%" echo RESULT: 0 passed, 1 failed
  goto end
)
call :start 2-alone
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 15 127.0.0.1 >nul
start "" "%ProgramFiles%\VistaExt\vxtray.exe"
ping -n 5 127.0.0.1 >nul
call :start 3-vistaext
"%ProgramFiles%\VistaExt\vxctl.exe" list >> "%LOG%" 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: 1 passed, 0 failed
:end
for %%d in ("%ProgramData%\MTA San Andreas All" "!X!\MTA\logs") do xcopy "%%~d" "%R%\mta\%%~nxd\" /e /i /q /y >nul 2>&1
shutdown /s /t 3 /f
exit /b
:start
start "" /d "!X!" "!X!\Multi Theft Auto.exe"
ping -n 26 127.0.0.1 >nul
"%UI%" list > "%R%\%1.txt" 2>&1
>> "%LOG%" echo == %1
tasklist | findstr /i "Multi gta_sa vxtray" >> "%LOG%"
(echo SHOT %1)>COM1
ping -n 5 127.0.0.1 >nul
taskkill /f /im "Multi Theft Auto.exe" >nul 2>&1
taskkill /f /im vxwatch.exe >nul 2>&1
goto :eof
