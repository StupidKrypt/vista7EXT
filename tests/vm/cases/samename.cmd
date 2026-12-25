@echo off
rem An older program that VistaExt does not run, with the name of a newer one that it starts through vxrun: the helpers it
rem starts are its own processes, not vxrun (tests/vm/plant/same.c).
rem   tests/vm/plant/build.sh; vmq.sh samename tests/vm/cases/samename.cmd <vm,...> out/dist/VistaExtSetup.exe out/plant/x86 out/plant/x64
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
for %%a in (%ARCH%) do (
  md C:\%%a\new C:\%%a\old C:\%%a\game
  copy /y "%S%\%%a\same-new.exe" C:\%%a\new\same%%a.exe >nul
  copy /y "%S%\%%a\same-old.exe" C:\%%a\old\same%%a.exe >nul
  copy /y "%S%\%%a\same-old.exe" C:\%%a\game\same%%a.exe >nul
  echo x> C:\%%a\game\BEClient_x64.dll
  C:\%%a\old\same%%a.exe
  if !errorlevel!==0 (call :ok "%%a before: the helper is its own process") else call :bad "%%a before: the helper is its own process (!errorlevel!)"
  "%ProgramFiles%\VistaExt\vxctl.exe" add C:\%%a\new\same%%a.exe >> "%LOG%" 2>&1
  reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\same%%a.exe" /v Debugger >> "%LOG%" 2>&1 || call :bad "%%a the test is worth nothing: no vxrun entry"
  C:\%%a\new\same%%a.exe
  if !errorlevel!==0 (call :ok "%%a the newer program's helper is its own process") else call :bad "%%a the newer program's helper is its own process (!errorlevel!)"
  C:\%%a\old\same%%a.exe
  if !errorlevel!==0 (call :ok "%%a the older one's, too") else call :bad "%%a the older one's, too (!errorlevel!)"
  C:\%%a\game\same%%a.exe
  >> "%LOG%" echo info %%a in a game's folder nothing is changed: !errorlevel! ^(1: vxrun^)
)
>> "%LOG%" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
exit /b 0
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
exit /b 0
