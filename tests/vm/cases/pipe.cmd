@echo off
rem Who may do what with the service's pipe: tests/vm/pipetest.c, alone (part of run.cmd too)
rem   vmq.sh pipe tests/vm/cases/pipe.cmd <vm,...> VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "B=x64"
if not exist "%SystemRoot%\SysWOW64" set "B=x86"
"%S%\VistaExtSetup.exe" /quiet
ping -n 6 127.0.0.1 >nul
"%S%\bin\%B%\pipetest.exe" > "%R%\pipetest.txt" 2>&1
set E=!errorlevel!
type "%R%\pipetest.txt"
if !E!==0 (echo RESULT: 1 passed, 0 failed> "%R%\results.txt") else echo RESULT: 0 passed, 1 failed ^(!E!^)> "%R%\results.txt"
type "%R%\pipetest.txt" >> "%R%\results.txt"
(echo done)>COM1
shutdown /s /t 3 /f
