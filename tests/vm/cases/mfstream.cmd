@echo off
rem tests/vm/mfstream.c: Windows' own (7 and later) and VistaExt's (Vista). Files: VistaExtSetup.exe mfstream64.exe mfstream32.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
set "D=mfplat.dll"
ver | find "6.0." >nul && set "D=mfpvx.dll"
for %%b in (64 32) do "%S%\mfstream%%b.exe" !D! >> "%LOG%" 2>&1
for /f %%n in ('find /c "FAIL" ^< "%LOG%"') do set BAD=%%n
for /f %%n in ('find /c "  ok " ^< "%LOG%"') do set OK=%%n
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 3 /f
