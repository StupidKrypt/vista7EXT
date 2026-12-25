@echo off
rem MFPutWaitingWorkItem: Windows' own (8, 8.1) and VistaExt's (Vista, 7): tests/vm/mfwait.c
rem   vmq.sh mfwait tests/vm/cases/mfwait.cmd <vm,...> VistaExtSetup.exe mfwait.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
start "" /wait "%S%\VistaExtSetup.exe" /quiet
> %R%\results.txt ver
set "A=mfpvx.dll"
ver | find "6.2." >nul && set "A="
ver | find "6.3." >nul && set "A="
"%S%\mfwait.exe" !A! >> %R%\results.txt 2>&1
shutdown /s /t 2 /f
