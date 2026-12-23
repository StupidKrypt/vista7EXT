@echo off
rem AVX in software on the real Windows (tests/avx/prog.c), as a program meets it:
rem   tests/vm/case.sh avx vista32,vista64 out/dist/VistaExtSetup.exe
rem   VX_VM_CPU=Nehalem-v1 tests/vm/case.sh avx win7x86,win7x64,win81x64 ...   (a processor without AVX)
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
if exist "%SystemRoot%\SysWOW64" call :one x86 SysWOW64
if not exist "%SystemRoot%\SysWOW64" call :one x86 System32
>> "%R%\results.txt" echo RESULT: !GOOD! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 3 /f
exit /b 0
:one
if "%1"=="x64" if not exist "%SystemRoot%\SysWOW64" goto :eof
mkdir "%SystemDrive%\avx%1"
copy /y "%CDR%\vxvm\bin\%1\prog.exe" "%SystemDrive%\avx%1\avxprog.exe" >nul
copy /y "%CDR%\vxvm\bin\%1\prog.exe" "%SystemDrive%\avx%1\avxbare.exe" >nul
>> "%R%\results.txt" echo ### %1
rem with VistaExt; with the switch off (as without VistaExt); the emulation inside the program, without VistaExt
"%ProgramFiles%\VistaExt\vxctl.exe" add "%SystemDrive%\avx%1\avxprog.exe" >nul 2>&1
"%SystemDrive%\avx%1\avxprog.exe" > "%R%\avx-%1.txt" 2>&1
"%SystemDrive%\avx%1\avxbare.exe" x >> "%R%\results.txt" 2>&1
set VX_NO_AVXEMU=1
"%SystemDrive%\avx%1\avxprog.exe" none >> "%R%\avx-%1.txt" 2>&1
set VX_NO_AVXEMU=
"%SystemDrive%\avx%1\avxbare.exe" own long >> "%R%\avx-%1.txt" 2>&1
type "%R%\avx-%1.txt" >> "%R%\results.txt"
for /f %%n in ('find /c "  ok  " ^< "%R%\avx-%1.txt"') do set /a GOOD+=%%n
for /f %%n in ('find /c "  FAIL  " ^< "%R%\avx-%1.txt"') do set /a BAD+=%%n
rem (ended half-way: no last line)
find " failed" "%R%\avx-%1.txt" >nul || set /a BAD+=1
goto :eof
