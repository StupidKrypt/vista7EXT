@echo off
rem Brave, Firefox and Discord as a user has them: in Program Files, started from there with VistaExt
rem installed and nothing else done. The browsers open page.html (beside this script's files), whose title
rem becomes "VXPAGE ok" when its script has drawn; no other window has it. Network for Discord:
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh web tests/vm/cases/web.cmd <vm,...> <page.html> <folder brave> <folder firefox> <folder discord> VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "S=%CDR%\vxvm"
set "B=%S%\bin\x64"
set /a OK=0, BAD=0
ver > "%LOG%"
for %%x in (sidebar.exe sipnotify.exe EOSNotify.exe) do taskkill /f /im %%x >nul 2>&1
"%B%\vmui.exe" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
call :say "VistaExtSetup.exe /quiet: exit code !errorlevel!"
copy /y "%S%\page.html" C:\ >nul
for %%a in (brave firefox discord) do if exist "%S%\%%a" xcopy "%S%\%%a" "%ProgramFiles%\VXT-%%a\" /e /i /q /y >nul
call :wait 60
call :one brave brave.exe "--no-first-run file:///C:/page.html" "VXPAGE ok"
call :one firefox core\firefox.exe "-no-remote file:///C:/page.html" "VXPAGE ok"
call :one discord Discord.exe "" "Discord"
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
copy /y "%ProgramData%\VistaExt\VistaExt.log" "%R%\" >nul 2>&1
wevtutil qe Application /c:40 /rd:true /f:text > "%R%\events-app.txt" 2>nul
call :say "RESULT: !OK! passed, !BAD! failed"
(echo done)>COM1
shutdown /s /t 5 /f
exit /b 0
:one
if not exist "%ProgramFiles%\VXT-%1\%~2" goto :eof
start "" "%ProgramFiles%\VXT-%1\%~2" %~3
"%B%\vmui.exe" wait 90 %4
set E=!errorlevel!
call :wait 26
"%B%\vmui.exe" wait 3 %4
if errorlevel 1 set E=1
2>nul >COM1 echo SHOT %1
call :wait 6
"%B%\vmui.exe" list > "%R%\windows-%1.txt" 2>&1
tasklist > "%R%\tasks-%1.txt"
rem (an error box has the name of its program, too)
findstr /i /c:"fatal" /c:"error occur" "%R%\windows-%1.txt" >nul && set E=2
if !E!==0 (set /a OK+=1& call :say "PASS: %1 shows its page or window, 25 seconds later too") else (set /a BAD+=1& call :say "FAIL: %1 shows nothing")
taskkill /f /t /im %~nx2 >nul 2>&1
call :wait 5
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
goto :eof
:say
>> "%LOG%" echo %~1
2>nul >COM1 echo %~1
goto :eof
