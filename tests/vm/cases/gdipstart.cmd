@echo off
rem GDI+ 1.1 for a program that names one of its functions in the import table (tests/vm/gdipstart.c). Vista.
rem   vmq.sh gdipstart tests/vm/cases/gdipstart.cmd vista64,vista32 VistaExtSetup.exe gdipstart-x64.exe gdipstart-x86.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set /a OK=0, BAD=0
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
md C:\gdt >nul 2>&1
copy /y "%S%\gdipstart-*.exe" C:\gdt\ >nul
"%ProgramFiles%\VistaExt\vxctl.exe" add C:\gdt >> "%R%\add.txt" 2>&1
set VX_TRACE=1
rem (an entry point that is not there: no box, which would wait)
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f >nul
for %%a in (x86 x64) do if not "%%a%PROCESSOR_ARCHITECTURE%"=="x64x86" (
  C:\gdt\gdipstart-%%a.exe > "%R%\out-%%a.txt" 2>&1
  set "E=!errorlevel!"
  if "!E!"=="0" (set /a OK+=1 & >> "%LOG%" echo ok   %%a) else (set /a BAD+=1 & >> "%LOG%" echo FAIL %%a: exit !E!)
  type "%R%\out-%%a.txt" >> "%LOG%"
)
dir /b "%windir%\WinSxS\*gdiplus*" > "%R%\sxs.txt" 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
