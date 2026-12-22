@echo off
rem The clean-up after removed programs with a real junction (tests/forget/forgettest.c).
rem   tests/vm/case.sh forget <vm> <out/test/forget/forgettest-<build>.exe as test.exe>
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
mkdir C:\u C:\other
mklink /J C:\u\link C:\other > "%R%\results.txt" 2>&1
"%CDR%\vxvm\test.exe" >> "%R%\results.txt" 2>&1
set "BAD=!errorlevel!"
if "!BAD!"=="0" (>> "%R%\results.txt" echo RESULT: 1 passed, 0 failed) else >> "%R%\results.txt" echo RESULT: 0 passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
