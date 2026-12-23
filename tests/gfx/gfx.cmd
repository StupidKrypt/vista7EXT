@echo off
rem gfxtest.exe on real Windows (tests/gfx/run_vm.sh): \vxvm\gfx\<build>-<arch> has the program and the companions,
rem old\<build>-<arch> the same with those of an earlier VistaExt, when there are any. No installation is needed.
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "B=win8"
ver | find " 6.0." >nul && set "B=vista"
ver | find " 6.1." >nul && set "B=win7"
set "A=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "A=x64 x86"
set /a P=0, F=0
for %%a in (%A%) do (
    call :one new-%%a "%CDR%\vxvm\gfx\%B%-%%a" ""
    for /f "tokens=1,3" %%x in ('findstr /r "^[0-9]*.passed" "%R%\new-%%a.txt"') do set /a P+=%%x, F+=%%y
    findstr /r "^[0-9]*.passed" "%R%\new-%%a.txt" >nul || set /a F+=1
    if not defined VXGFX_ONLYNEW (
        call :one native-%%a "%CDR%\vxvm\gfx\%B%-%%a" native
        if exist "%CDR%\vxvm\old\%B%-%%a" call :one old-%%a "%CDR%\vxvm\old\%B%-%%a" ""
    )
)
2>nul >COM1 echo SHOT end
>> "%R%\results.txt" echo RESULT: %P% passed, %F% failed
(echo done)>COM1
shutdown /s /t 1 /f
exit /b
:one
pushd %2
gfxtest.exe %~3 > "%R%\%1.txt" 2>&1
>> "%R%\results.txt" echo %1: exit !errorlevel!
popd
exit /b
