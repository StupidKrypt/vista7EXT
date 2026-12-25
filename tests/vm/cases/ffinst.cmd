@echo off
rem Firefox installed as a person does it: one of Mozilla's installers in Downloads, started from there with
rem VistaExt installed and nothing else done. Pictures and window texts every 20 seconds. The full installer
rem gets Enter on each page. Passes when Firefox is installed and its window comes up.
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh ffinst tests/vm/cases/ffinst.cmd <vm,...> VistaExtSetup.exe <FirefoxStub.exe or FirefoxFull64.exe>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "UI=%S%\bin\x64\vmui.exe"
if not exist "%SystemRoot%\SysWOW64" set "UI=%S%\bin\x86\vmui.exe"
set /a OK=0, BAD=0
ver > "%LOG%"
"%UI%" res 1280 1024 >nul 2>&1
for %%x in (sidebar.exe sipnotify.exe EOSNotify.exe) do taskkill /f /im %%x >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
>> "%LOG%" echo VistaExtSetup.exe /quiet: exit code !errorlevel!
ping -n 20 127.0.0.1 >nul
set "DL=%USERPROFILE%\Downloads"
if not exist "%DL%" mkdir "%DL%"
set "F="
for %%f in ("%S%\Firefox*.exe") do (copy /y "%%f" "%DL%\" >nul & set "F=%DL%\%%~nxf")
>> "%LOG%" echo starting %F%
start "" "%F%"
set I=
for /l %%n in (1,1,15) do if not defined I (
    ping -n 21 127.0.0.1 >nul
    (echo SHOT ff%%n)>COM1
    >> "%R%\windows.txt" echo ==== %%n
    "%UI%" list >> "%R%\windows.txt" 2>&1
    echo %F% | find /i "Full" >nul && "%UI%" key "Mozilla Firefox Setup" 13 >nul 2>&1
    echo %F% | find /i "Esr" >nul && "%UI%" key "Mozilla Firefox Setup" 13 >nul 2>&1
    tasklist | find /i "firefox.exe" >nul && set I=%%n
)
ping -n 41 127.0.0.1 >nul
(echo SHOT last)>COM1
"%UI%" list > "%R%\windows-end.txt" 2>&1
tasklist > "%R%\tasks.txt"
dir /s /b "%ProgramFiles%\Mozilla Firefox\firefox.exe" "%ProgramFiles(x86)%\Mozilla Firefox\firefox.exe" "%LocalAppData%\Mozilla Firefox\firefox.exe" >> "%LOG%" 2>nul && (set /a OK+=1& >> "%LOG%" echo ok   Firefox is installed) || (set /a BAD+=1& >> "%LOG%" echo FAIL Firefox is installed)
find /i "MozillaWindowClass" "%R%\windows-end.txt" >nul && (set /a OK+=1& >> "%LOG%" echo ok   its window is there) || (set /a BAD+=1& >> "%LOG%" echo FAIL its window is there)
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%TEMP%\*.log" "%R%\temp\" /i /q /y >nul 2>&1
wevtutil qe Application /c:40 /rd:true /f:text > "%R%\events-app.txt" 2>nul
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
