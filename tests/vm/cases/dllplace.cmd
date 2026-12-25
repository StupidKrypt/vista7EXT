@echo off
rem Windows' DLLs keep their place in programs VistaExt runs (tests/vm/dllplace.c). Windows deals the places out anew at each
rem start, so this looks at six starts. With BraveBrowserStandaloneSetup.exe there: Brave, at a start that has user32 behind
rem kernel32 (up to 80 starts), where the released 1.9 moved user32.
rem   VX_VM_NET=1 vmq.sh dllplace tests/vm/cases/dllplace.cmd <64-bit vm,...> VistaExtSetup.exe dllplace.exe [Brave's setup]
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "B=%ProgramFiles%\BraveSoftware\Brave-Browser\Application\brave.exe"
rem (starts.txt: how many starts. Windows 8 needs 16: it is only at one start in three that there is no room 1.25 GB up)
set MAX=6
if exist "%S%\starts.txt" set /p MAX=<"%S%\starts.txt"
set N=0
if exist C:\dllplace.n set /p N=<C:\dllplace.n
if !N!==0 (
  > "%LOG%" ver
  md C:\vxp C:\vxv
  copy /y "%S%\dllplace.exe" C:\vxp\plain.exe >nul
  copy /y "%S%\dllplace.exe" C:\vxv\with.exe >nul
  start "" /wait "%S%\VistaExtSetup.exe" /quiet
  ping -n 12 127.0.0.1 >nul
  "%ProgramFiles%\VistaExt\vxctl.exe" add C:\vxv\with.exe >> "%LOG%" 2>&1
  if exist "%S%\BraveBrowserStandaloneSetup.exe" (
    md "%USERPROFILE%\Downloads" 2>nul
    copy /y "%S%\BraveBrowserStandaloneSetup.exe" "%USERPROFILE%\Downloads\" >nul
    start "" /wait "%USERPROFILE%\Downloads\BraveBrowserStandaloneSetup.exe" /silent /install
    ping -n 25 127.0.0.1 >nul
    taskkill /f /im brave.exe >nul 2>&1
  )
  goto next
)
ping -n 8 127.0.0.1 >nul
start "" /min C:\vxp\plain.exe /hold
ping -n 6 127.0.0.1 >nul
C:\vxp\plain.exe > C:\p.txt
C:\vxv\with.exe > C:\w.txt
C:\vxp\plain.exe /user32 > C:\u.txt
set U=!errorlevel!
for /f "delims=" %%l in (C:\u.txt) do >> "%LOG%" echo start !N!: %%l
fc C:\p.txt C:\w.txt > C:\d.txt
if errorlevel 1 (
  >> "%LOG%" echo FAIL start !N!: a DLL is somewhere else with VistaExt
  type C:\d.txt >> "%LOG%"
  >> C:\bad.txt echo x
) else (>> "%LOG%" echo ok   start !N!: every DLL is in its place& >> C:\good.txt echo x)
if not exist "%S%\BraveBrowserStandaloneSetup.exe" (if !N! geq !MAX! (goto end) else (goto next))
if !U!==0 (if !N! geq 80 (goto end) else (goto next))
>> "%LOG%" echo user32 is behind kernel32: Brave now
for /l %%n in (1,1,10) do (
  start "" "%B%" --no-first-run https://example.com/
  ping -n 15 127.0.0.1 >nul
  (echo SHOT brave%%n)>COM1
  ping -n 4 127.0.0.1 >nul
  taskkill /f /im brave.exe >nul 2>&1
  ping -n 4 127.0.0.1 >nul
)
set F=0
for /f %%c in ('find /i "brave.exe" ^< "%ProgramData%\VistaExt Diagnostics\programs.log" ^| find "(0xC0000005)" /c') do set /a F+=%%c
for /f %%c in ('find /i "brave.exe" ^< "%ProgramData%\VistaExt Diagnostics\programs.log" ^| find "(0x80000003)" /c') do set /a F+=%%c
for /f %%c in ('dir /b "%ProgramData%\VistaExt Diagnostics\errors" ^| find /c "brave.exe"') do >> "%LOG%" echo Brave: %%c error reports
if !F!==0 (>> "%LOG%" echo ok   Brave: no process crashed& >> C:\good.txt echo x) else (>> "%LOG%" echo FAIL Brave: !F! processes crashed& >> C:\bad.txt echo x)
goto end
:next
set /a N+=1
> C:\dllplace.n echo !N!
shutdown /r /t 2 /f
exit /b
:end
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
set OK=0& set BAD=0
if exist C:\good.txt for /f %%c in ('find /c "x" ^< C:\good.txt') do set OK=%%c
if exist C:\bad.txt for /f %%c in ('find /c "x" ^< C:\bad.txt') do set BAD=%%c
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 3 /f
