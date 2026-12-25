@echo off
rem A browser that a script starts just after sign-in (src/kernelvx/process.c, wait_for_startup_job). On Vista the
rem script is in Explorer's job for startup programs, in which its sandboxed helpers were refused, and it ended.
rem Passes when no helper was refused and the browser is whole within 100 seconds.
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh startup tests/vm/cases/startup.cmd <vm,...> VistaExtSetup.exe BraveBrowserStandaloneSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
if exist C:\phase goto two
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
md "%USERPROFILE%\Downloads" 2>nul
copy /y "%S%\BraveBrowserStandaloneSetup.exe" "%USERPROFILE%\Downloads\" >nul
start "" /wait "%USERPROFILE%\Downloads\BraveBrowserStandaloneSetup.exe" /silent /install
ping -n 25 127.0.0.1 >nul
taskkill /f /im brave.exe >nul 2>&1
echo x> C:\phase
shutdown /r /t 2 /f
exit /b
:two
start "" "%ProgramFiles%\BraveSoftware\Brave-Browser\Application\brave.exe" --no-first-run --enable-logging --v=0 --log-file=C:\brave.log https://example.com/
for /l %%n in (1,1,18) do (
  ping -n 6 127.0.0.1 >nul
  for /f %%c in ('tasklist ^| find /c "brave.exe"') do if %%c lss 5 >> "%LOG%" echo %%n: %%c processes
)
(echo SHOT start)>COM1
set /a OK=0, BAD=0, F=0, N=0
for /f %%c in ('find /c "launch failed" ^< C:\brave.log') do set F=%%c
for /f %%c in ('tasklist ^| find /c "brave.exe"') do set N=%%c
if exist C:\brave.log if !F!==0 (set /a OK+=1& >> "%LOG%" echo ok   no helper was refused) else (set /a BAD+=1& >> "%LOG%" echo FAIL !F! helpers were refused)
if not exist C:\brave.log (set /a BAD+=1& >> "%LOG%" echo FAIL Brave did not start)
if !N! geq 5 (set /a OK+=1& >> "%LOG%" echo ok   !N! processes) else (set /a BAD+=1& >> "%LOG%" echo FAIL only !N! processes)
ping -n 4 127.0.0.1 >nul
copy C:\brave.log %R%\ >nul
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 2 /f
