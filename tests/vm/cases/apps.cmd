@echo off
rem Portable programs, each as someone uses it: unpacked in Downloads, started, looked at, closed.
rem apps\apps.txt says what to start, one line each: name;program;arguments;kind
rem   kind: win (a window of this program must be there), or a text the command line program must print
rem   VX_VM_NET=1 VX_VM_MEM=6144 vmq.sh apps tests/vm/cases/apps.cmd <vm,...> VistaExtSetup.exe <folder "apps">
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "UI=%S%\bin\x64\vmui.exe"
set "T=%USERPROFILE%\Downloads"
set /a OK=0, BAD=0
> "%LOG%" ver
"%UI%" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
if not exist "%T%" md "%T%"
if exist "%S%\apps\runtimes.txt" "%ProgramFiles%\VistaExt\vxctl.exe" runtimes get > "%R%\runtimes.txt" 2>&1
call :wait 20
for /f "usebackq tokens=1-4 delims=;" %%a in ("%S%\apps\apps.txt") do call :app "%%a" "%%b" "%%c" "%%d"
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%LOCALAPPDATA%\VistaExt" "%R%\vxuser\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:app
set "N=%~1"
set "X=%T%\%~1\%~2"
set "A=%~3"
if "!A!"=="-" set "A="
for %%p in ("%X%") do set "E=%%~nxp"
robocopy "%S%\apps\%N%" "%T%\%N%" /e /njh /njs /ndl /nfl /np /a-:R >nul
rem (as after unpacking: some seconds until someone starts it)
call :wait 12
pushd "%T%\%N%"
if not "%~4"=="win" goto con
start "" "%X%" !A!
call :wait 45
(echo SHOT %N%)>COM1
call :wait 4
"%UI%" list > "%R%\win-%N%.txt" 2>&1
call :haswin "%E%" "%R%\win-%N%.txt"
if errorlevel 1 (set /a BAD+=1 & >> "%LOG%" echo FAIL %N%: no window) else (set /a OK+=1 & >> "%LOG%" echo ok   %N%: a window)
tasklist | find /i "%E:~0,20%" >> "%LOG%"
taskkill /f /t /im "%E%" >nul 2>&1
taskkill /f /im vxwatch.exe >nul 2>&1
call :wait 4
popd
goto :eof
:con
start "" /b cmd /c ""%X%" !A! > "%R%\out-%N%.txt" 2>&1 & call echo ended ^%%errorlevel^%% >> "%R%\out-%N%.txt""
for /l %%n in (1,1,20) do (find "ended " "%R%\out-%N%.txt" >nul 2>&1 || call :wait 3)
find /i "%~4" "%R%\out-%N%.txt" >nul
if errorlevel 1 (set /a BAD+=1 & >> "%LOG%" echo FAIL %N%: "%~4" not printed & (echo SHOT %N%)>COM1) else (set /a OK+=1 & >> "%LOG%" echo ok   %N%: "%~4")
taskkill /f /im "%E%" >nul 2>&1
popd
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
rem (vmui names a window's process by its number)
:haswin
for /f "tokens=2 delims=," %%p in ('tasklist /nh /fo csv /fi "imagename eq %~1"') do (
  findstr /b /c:"  pid %%~p " %2 >nul && exit /b 0
)
exit /b 1
