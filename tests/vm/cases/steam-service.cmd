@echo off
rem Steam's service on Vista: Windows says it stopped working (a function is missing). VistaExt leaves it alone and
rem its icon asks; after the user's yes (here: the same command) it runs, told the real Windows version.
rem   VX_VM_NET=1 VX_VM_MEM=4096 VX_VM_SMP=4 vmq.sh steamsvc tests/vm/cases/steam-service.cmd vista64 VistaExtSetup.exe SteamSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
set "PF=%ProgramFiles(x86)%"
if "%PF%"=="" set "PF=%ProgramFiles%"
set "CS=%PF%\Common Files\Steam"
start "" /wait "%S%\VistaExtSetup.exe" /quiet
start "" "%ProgramFiles%\VistaExt\vxtray.exe"
ping -n 12 127.0.0.1 >nul
start "" /wait "%S%\SteamSetup.exe" /S
rem (VistaExt looks at a new program some seconds after its last file)
ping -n 20 127.0.0.1 >nul
start "" "%PF%\Steam\steam.exe"
rem its first start updates itself: until the service's file is there and has failed
for /l %%n in (1,1,60) do (
    reg query HKLM\SOFTWARE\VistaExt /v SteamServiceId >nul 2>&1 || ping -n 11 127.0.0.1 >nul
)
ping -n 8 127.0.0.1 >nul
(echo SHOT asked)>COM1
ping -n 5 127.0.0.1 >nul
reg query HKLM\SOFTWARE\VistaExt /v SteamServiceId >nul 2>&1
call :is 0 !errorlevel! "VistaExt noticed that Steam's service failed"
reg query HKLM\SOFTWARE\VistaExt\Layers /s 2>nul | find /i "Common Files\Steam" >nul
call :is 1 !errorlevel! "and did not set it up by itself"
tasklist /v /fi "imagename eq vxtray.exe" >> "%LOG%" 2>&1
"%S%\bin\x64\vmui.exe" list >> "%LOG%" 2>&1
taskkill /f /im steam.exe >nul 2>&1
taskkill /f /im steamwebhelper.exe >nul 2>&1
taskkill /f /im WerFault.exe >nul 2>&1
rem the user's yes: R, the button's key
"%S%\bin\x64\vmui.exe" key VistaExt 82 >> "%LOG%" 2>&1
ping -n 16 127.0.0.1 >nul
(echo SHOT yes)>COM1
"%S%\bin\x64\vmui.exe" gone 3 VistaExt >> "%LOG%" 2>&1
call :is 0 !errorlevel! "and the question does not come back"
reg query HKLM\SOFTWARE\VistaExt\Layers /s 2>nul | find /i "Common Files\Steam" >> "%LOG%"
call :is 0 !errorlevel! "after yes the folder is in the list"
for /f %%c in ('wevtutil qe Application /q:"*[System[Provider[@Name='Application Error']]]" /f:text ^| find /c /i "SteamService"') do set "N1=%%c"
start "" "%PF%\Steam\steam.exe"
ping -n 91 127.0.0.1 >nul
(echo SHOT after)>COM1
sc query "Steam Client Service" >> "%LOG%" 2>&1
sc start "Steam Client Service" >> "%LOG%" 2>&1
ping -n 6 127.0.0.1 >nul
sc query "Steam Client Service" >> "%LOG%" 2>&1
sc query "Steam Client Service" | find "RUNNING" >nul
call :is 0 !errorlevel! "Steam's service runs"
for /f %%c in ('wevtutil qe Application /q:"*[System[Provider[@Name='Application Error']]]" /f:text ^| find /c /i "SteamService"') do set "N2=%%c"
>>"%LOG%" echo failures: before !N1!, after !N2!
call :is "!N1!" "!N2!" "no new failure of it"
"%S%\bin\x64\vmui.exe" list >> "%LOG%" 2>&1
type "%CS%\service_log.txt" >> "%LOG%" 2>&1
dir "%CS%" >> "%LOG%" 2>&1
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
goto :eof
:is
if "%~1"=="%~2" (set /a OK+=1 & >>"%LOG%" echo ok   %~3) else (set /a BAD+=1 & >>"%LOG%" echo FAIL %~3 ^(%~2, wanted %~1^))
goto :eof
