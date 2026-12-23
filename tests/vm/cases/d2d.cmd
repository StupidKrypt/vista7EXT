@echo off
rem Direct2D's "hardware only" and WICImagingFactory2 on the real Windows (tests/d2d/real.c), VistaExt installed:
rem   tests/vm/case.sh d2d vista32,vista64,win7x86,win7x64 out/dist/VistaExtSetup.exe
rem VX_VM_CLEAN=1: the bare Windows (Vista without Platform Update has no Direct2D; 7 without KB2670838).
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
ver > "%R%\results.txt"
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
set /a GOOD=0, BAD=0
call :one x64 System32
call :one x86 SysWOW64
if not exist "%SystemRoot%\SysWOW64" call :one x86 System32
>> "%R%\results.txt" echo RESULT: !GOOD! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 3 /f
exit /b 0
:one
if not exist "%SystemRoot%\%2\d2vx.dll" goto :eof
if "%1"=="x64" if not exist "%SystemRoot%\SysWOW64" goto :eof
mkdir "%SystemDrive%\d2d%1"
copy /y "%CDR%\vxvm\bin\%1\real.exe" "%SystemDrive%\d2d%1\" >nul
>> "%R%\results.txt" echo ### %1
set VX_TRACE=1
"%SystemDrive%\d2d%1\real.exe" d2vx.dll olevx.dll > "%R%\d2d-%1.txt" 2>&1
set VX_TRACE=
type "%R%\d2d-%1.txt" >> "%R%\results.txt"
for /f %%n in ('find /c "  ok  " ^< "%R%\d2d-%1.txt"') do set /a GOOD+=%%n
for /f %%n in ('find /c "  FAIL  " ^< "%R%\d2d-%1.txt"') do set /a BAD+=%%n
rem (ended half-way: no last line)
find " failed" "%R%\d2d-%1.txt" >nul || set /a BAD+=1
goto :eof
