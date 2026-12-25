@echo off
rem Programs that import functions no Windows from Vista to 8.1 has (tests/lacking): Windows does not start them, with
rem VistaExt they start, and each such function says "not supported" (src/vxno). As a program, and as a DLL of one.
rem   TESTDIR=out/test-b tests/lacking/run.sh only-build
rem   vmq.sh lacking tests/vm/cases/lacking.cmd <vm,...> out/dist/VistaExtSetup.exe out/test-b/lacking/x86 out/test-b/lacking/x64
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
for %%a in (%ARCH%) do (
  for %%d in (before with) do (
    md C:\lk\%%d\%%a
    copy /y "%S%\%%a\*.exe" C:\lk\%%d\%%a\ >nul
    copy /y "%S%\%%a\victim.dll" C:\lk\%%d\%%a\ >nul
    ren C:\lk\%%d\%%a\user.exe lkuser.exe
  )
  call :run before %%a victim
  if !E!==0 (call :bad "%%a: Windows starts it without VistaExt: the test shows nothing") else call :ok "%%a: Windows alone does not start it (!E!)"
  call :run before %%a lkuser
  if !E!==99 (call :ok "%%a: Windows alone does not load the DLL") else call :bad "%%a: Windows alone loads the DLL (!E!)"
)
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
for %%a in (%ARCH%) do for %%p in (victim lkuser) do (
  "%ProgramFiles%\VistaExt\vxctl.exe" add C:\lk\with\%%a\%%p.exe >> "%LOG%" 2>&1
  call :run with %%a %%p
  if !E!==0 (call :ok "%%a %%p: it starts, and every answer is right") else call :bad "%%a %%p: !E!"
)
"%ProgramFiles%\VistaExt\vxctl.exe" uses C:\lk\with "%R%\uses.txt" >nul 2>&1
find "NOT SUPPORTED, BUT IT STARTS" "%R%\uses.txt" >nul && (call :ok "the list of what it uses says so") || call :bad "the list of what it uses does not say so"
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:run
pushd C:\lk\%1\%2
%3.exe > C:\o.txt 2>&1
set E=!errorlevel!
popd
>> "%LOG%" echo ### %1 %2 %3: exit !E!
type C:\o.txt >> "%LOG%"
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
goto :eof
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
