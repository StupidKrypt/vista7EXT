@echo off
rem Multi Theft Auto's own build for Windows 7 and 8 on Vista. Nothing of MTA's is changed and VistaExt is not hidden:
rem 1. its setup is told Windows 7 (it refuses Vista by version only);
rem 2. the game's folder, registered by hand as a user would, told this Windows' REAL version.
rem Files: VistaExtSetup.exe mtasa_maetro-1.6.exe mtaapp (the unpacked files)
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
mkdir C:\dl & copy "%S%\mtasa_maetro-1.6.exe" C:\dl >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN7 C:\dl >> "%LOG%" 2>&1
start "" C:\dl\mtasa_maetro-1.6.exe
ping -n 21 127.0.0.1 >nul
(echo SHOT setup)>COM1
ping -n 5 127.0.0.1 >nul
taskkill /f /im mtasa_maetro-1.6.exe >nul 2>&1
xcopy /e /i /q /y "%S%\mtaapp" "C:\Games\MTA San Andreas 1.6" >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:REAL "C:\Games\MTA San Andreas 1.6" >> "%LOG%" 2>&1
start "" /d "C:\Games\MTA San Andreas 1.6" "C:\Games\MTA San Andreas 1.6\Multi Theft Auto.exe"
for /l %%n in (1,1,6) do (ping -n 21 127.0.0.1 >nul & (echo SHOT mta%%n)>COM1)
tasklist /v /fi "imagename eq Multi Theft Auto.exe" >> "%LOG%" 2>&1
tasklist /fi "imagename eq Multi Theft Auto.exe" | find /i "Multi Theft" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   MTA still runs after two minutes) || (set /a BAD+=1 & >>"%LOG%" echo FAIL MTA has ended)
xcopy /e /i /q /y "C:\Games\MTA San Andreas 1.6\MTA\logs" "%R%\mtalogs" >nul 2>&1
xcopy /e /i /q /y "%ProgramData%\MTA San Andreas All" "%R%\mtadata" >nul 2>&1
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
