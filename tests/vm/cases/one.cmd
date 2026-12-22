@echo off
rem Runs \vxvm\test.exe once, without VistaExt, and keeps what it prints.
rem   tests/vm/case.sh one <vm> <folder>/test.exe
setlocal enableextensions enabledelayedexpansion
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
"%~1\vxvm\test.exe" > "%R%\results.txt" 2>&1
set "EC=!errorlevel!"
if "!EC!"=="0" (>> "%R%\results.txt" echo RESULT: 1 passed, 0 failed) else >> "%R%\results.txt" echo RESULT: 0 passed, 1 failed ^(!EC!^)
(echo done)>COM1
shutdown /s /t 5 /f
