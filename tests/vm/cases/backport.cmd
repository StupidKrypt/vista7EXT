@echo off
rem The backport checks (tests/backport) on real Windows: Windows' own functions
rem first, then VistaExt's companions of this Windows, loaded from the CD.
rem   vmq.sh backport tests/vm/cases/backport.cmd <vm,...> out/backport/cd
rem The section names to run are in cd\sections.txt (one line; empty: all).
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "OS=win8"
ver | find "6.0." >nul && set "OS=vista"
ver | find "6.1." >nul && set "OS=win7"
set "SEC="
if exist "%CDR%\vxvm\cd\sections.txt" set /p SEC=<"%CDR%\vxvm\cd\sections.txt"
xcopy /e /q /y "%CDR%\vxvm\cd" C:\bp\ >nul
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
set /a OKN=0, BAD=0
for %%a in (%ARCH%) do (
    call :one %%a own own
    call :one %%a vx "vx C:\bp\%%a\!OS!"
)
>> "%R%\results.txt" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:one
>> "%R%\results.txt" echo ### %1 %2
C:\bp\%1\bptest.exe %~3 %SEC% >> "%R%\results.txt" 2>&1
set E=!errorlevel!
if "!E!"=="0" (set /a OKN+=1) else (set /a BAD+=1& >> "%R%\results.txt" echo exit !E!)
goto :eof
