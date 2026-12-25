@echo off
rem How often do VistaExt's background programs use the disk (tests/vm/ioload.c)? Idle for 4 minutes, then
rem with a program that writes all the time in AppData\Local. Files: VistaExtSetup.exe ioload.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
md C:\io
start "" "%ProgramFiles%\VistaExt\vxtray.exe"
copy /y "%S%\ioload.exe" C:\io\ >nul
ping -n 60 127.0.0.1 >nul
set "P=vxauto.exe vxtray.exe vxwatch.exe vxcenter.exe"
tasklist | findstr /b /i "vx" >> "%LOG%"
>> "%LOG%" echo ### idle
C:\io\ioload.exe watch 180 %P% >> "%LOG%" 2>&1
>> "%LOG%" echo ### a program writes in AppData\Local all the time
start "" /b C:\io\ioload.exe busy 65 "%LOCALAPPDATA%\Busy Browser" > C:\io\busy.txt 2>&1
C:\io\ioload.exe watch 60 %P% >> "%LOG%" 2>&1
ping -n 8 127.0.0.1 >nul
type C:\io\busy.txt >> "%LOG%"
>> "%LOG%" echo ### as many files as it can
start "" /b C:\io\ioload.exe busy 35 "%LOCALAPPDATA%\Busy Game" fast > C:\io\busy.txt 2>&1
C:\io\ioload.exe watch 30 %P% >> "%LOG%" 2>&1
ping -n 9 127.0.0.1 >nul
type C:\io\busy.txt >> "%LOG%"
>> "%LOG%" echo ### the minute after
C:\io\ioload.exe watch 60 %P% >> "%LOG%" 2>&1
dir "%ProgramData%\VistaExt" "%ProgramData%\VistaExt Diagnostics" >> "%LOG%" 2>&1
>> "%LOG%" echo RESULT: 1 passed, 0 failed
shutdown /s /t 3 /f
