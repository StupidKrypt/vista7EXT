@echo off
rem Error reporting through ext-ms-win-wer-reporting-l1-1-0.dll, as games' D3D12Core.dll imports it (tests/werset).
rem   TESTDIR=out/test-b bash tests/werset/build.sh
rem   vmq.sh werset tests/vm/cases/werset.cmd <vm,...> out/dist/VistaExtSetup.exe .../wer-x64.exe .../wer-x86.exe [D3D12Core.dll, 64-bit]
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
rem (the box "the program can't start" must not wait for a click)
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f >nul
rem (Windows 8 and 8.1 have this set themselves)
set "OLD="
ver | find " 6.0." >nul && set OLD=1
ver | find " 6.1." >nul && set OLD=1
md C:\w\before C:\w\with
for %%a in (%ARCH%) do (
  copy /y "%S%\wer-%%a.exe" C:\w\before\ >nul
  copy /y "%S%\wer-%%a.exe" C:\w\with\ >nul
  C:\w\before\wer-%%a.exe
  set E=!errorlevel!
  if defined OLD (if !E!==0 (call :bad "%%a: Windows starts it without VistaExt: the test shows nothing") else call :ok "%%a: Windows alone does not start it (!E!)")
  if not defined OLD if !E!==0 (call :ok "%%a: this Windows has the set itself") else call :bad "%%a: Windows 8 has the set, but: !E!"
)
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
for %%a in (%ARCH%) do (
  "%ProgramFiles%\VistaExt\vxctl.exe" add C:\w\with\wer-%%a.exe >> "%LOG%" 2>&1
  C:\w\with\wer-%%a.exe
  if !errorlevel!==0 (call :ok "%%a: a report is made, filled in and closed") else call :bad "%%a: !errorlevel!"
)
if exist "%S%\D3D12Core.dll" if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" (
  md C:\w\d3d & copy /y "%S%\D3D12Core.dll" C:\w\d3d\ >nul
  "%ProgramFiles%\VistaExt\vxpatch.exe" /check C:\w\d3d > "%R%\d3d.txt" 2>&1
  type "%R%\d3d.txt" >> "%LOG%"
  find "D3D12Core.dll" "%R%\d3d.txt" >nul && (call :ok "D3D12Core.dll was looked at") || call :bad "D3D12Core.dll was not looked at"
  find "WerReport" "%R%\d3d.txt" >nul && (call :bad "D3D12Core.dll: WerReport... still missing") || call :ok "D3D12Core.dll: nothing of WerReport... missing"
)
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
goto :eof
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
