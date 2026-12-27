@echo off
rem QueryPerformanceCounter and the precise clock: plain Windows, then with VistaExt. For the processor's constant counter:
rem   VX_VM_CPU=host,migratable=no,+invtsc vmq.sh counter tests/vm/cases/counter.cmd vista32,win7x64 VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 15 127.0.0.1 >nul
set "P=C:\vxt\mem"
mkdir "%P%"
set "A=x86"
if "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "A=x64 x86"
for %%a in (%A%) do (
  mkdir "%P%\%%a"
  copy /y "%S%\bin\%%a\vxbench*.exe" "%P%\%%a\" >nul
  copy /y "%S%\bin\%%a\benchdll.dll" "%P%\%%a\" >nul
)
"%ProgramFiles%\VistaExt\vxpatch.exe" /memory /q "%P%" >nul
for %%a in (%A%) do (
  >> "%LOG%" echo --- %%a plain Windows
  "%P%\%%a\vxbench-native.exe" | findstr /i "Performance Precise" >> "%LOG%"
  >> "%LOG%" echo --- %%a VistaExt
  "%P%\%%a\vxbench.exe" | findstr /i "Performance Precise" >> "%LOG%"
)
>> "%LOG%" echo --- switched off
set VX_NO_FAST_COUNTER=1
for %%a in (%A%) do "%P%\%%a\vxbench.exe" | findstr /i "Performance Precise" >> "%LOG%"
find "went back: 0 times" "%LOG%" >nul
if errorlevel 1 (>> "%LOG%" echo RESULT: 0 passed, 1 failed) else >> "%LOG%" echo RESULT: 1 passed, 0 failed
shutdown /s /t 3 /f
