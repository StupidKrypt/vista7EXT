@echo off
rem ShareX as Steam puts it on the disk (no setup): <Steam>\steamapps\common\ShareX\ShareX\ShareX.exe
rem A games' folder: VistaExt leaves it alone until the user adds it.
rem   VX_VM_NET=1 VX_VM_MEM=6144 vmq.sh shxsteam tests/vm/cases/sharex-steam.cmd <64-bit vm,...> VistaExtSetup.exe ShareX
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
taskkill /f /im EOSNotify.exe >nul 2>&1
"%S%\bin\x64\vmui.exe" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 15 127.0.0.1 >nul
set "D=%ProgramFiles(x86)%\Steam\steamapps\common\ShareX\ShareX"
xcopy "%S%\ShareX" "%D%" /e /i /q /y >nul
"%ProgramFiles%\VistaExt\vxctl.exe" add "%D%" > "%R%\add.txt" 2>&1
for /l %%k in (1,1,4) do "%S%\bin\x64\vmui.exe" close "class:CabinetWClass" >nul 2>&1
start "" "%D%\ShareX.exe"
"%S%\bin\x64\vmui.exe" wait 60 "ShareX 21" && (call :ok "its window opens") || call :bad "its window opens"
ping -n 10 127.0.0.1 >nul
"%S%\bin\x64\vmui.exe" key "ShareX 21" 16 >nul 2>&1
(echo SHOT window)>COM1
"%S%\bin\x64\vmui.exe" list > "%R%\windows.txt" 2>&1
for /f "tokens=2" %%p in ('tasklist /nh /fi "imagename eq ShareX.exe"') do set "PID1=%%p"
for %%c in (PrintScreen ActiveWindow PrintScreen) do (
  "%D%\ShareX.exe" -%%c
  ping -n 13 127.0.0.1 >nul
)
(echo SHOT work)>COM1
set /a PICS=0
for /r "%USERPROFILE%\Documents\ShareX" %%p in (*.png *.jpg) do (set /a PICS+=1 & copy /y "%%p" "%R%\pic!PICS!%%~xp" >nul)
if !PICS! geq 3 (call :ok "it takes pictures of the screen: !PICS!") else call :bad "it takes pictures of the screen: !PICS! of 3"
tasklist /nh /fi "pid eq !PID1!" | find /i "ShareX.exe" >nul && (call :ok "the same ShareX still runs after them") || call :bad "it ended while taking them"
taskkill /f /im ShareX.exe >nul 2>&1
ping -n 6 127.0.0.1 >nul
start "" "%D%\ShareX.exe"
"%S%\bin\x64\vmui.exe" wait 60 "ShareX 21" && (call :ok "it starts again") || call :bad "it starts again"
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag" /e /i /q /y >nul 2>&1
xcopy "%USERPROFILE%\Documents\ShareX\Logs" "%R%\sharexlogs\" /e /i /q /y >nul 2>&1
wevtutil qe Application /c:25 /rd:true /f:text > "%R%\events.txt" 2>&1
dir /b /ad "%ProgramData%\VistaExt Diagnostics\errors" 2>nul | find /i "ShareX" >nul && (call :bad "VistaExt reported errors of it") || call :ok "no error reports"
>>"%LOG%" echo RESULT: %OKN% passed, %BAD% failed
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
