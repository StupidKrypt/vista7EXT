@echo off
rem unity.exe on real Windows: \vxvm\unity\<build>-<arch> has it, UnityPlayer.dll and the companions (tests/unity/run_vm.sh)
setlocal enableextensions enabledelayedexpansion
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "B=win8"
ver | find " 6.0." >nul && set "B=vista"
ver | find " 6.1." >nul && set "B=win7"
set "A=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "A=x64 x86"
set /a P=0, F=0
for %%a in (%A%) do (
    pushd "%~1\vxvm\unity\%B%-%%a"
    unity.exe > "%R%\unity-%%a.txt" 2>&1
    >> "%R%\results.txt" echo %%a: exit !errorlevel!
    popd
    findstr /b "unity:" "%R%\unity-%%a.txt" >nul || set /a F+=1
    for /f "tokens=2,4" %%x in ('findstr /b "unity:" "%R%\unity-%%a.txt"') do set /a P+=%%x, F+=%%y
)
>> "%R%\results.txt" echo RESULT: %P% passed, %F% failed
(echo done)>COM1
shutdown /s /t 1 /f
