@echo off
rem Signatures checked inside the loader's call and on another thread at once (tests/vm/trustlock.c).
rem   vmq.sh trustlock tests/vm/cases/trustlock.cmd <vm,...> VistaExtSetup.exe <folder "tl": trustlock.exe, signed.exe>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
copy /y "%S%\tl\*.exe" "%TEMP%\" >nul
set P=0& set F=0
for /l %%n in (1,1,3) do "%TEMP%\trustlock.exe" "%TEMP%\signed.exe" windows >> "%LOG%" 2>&1
start "" /b "%TEMP%\trustlock.exe" "%TEMP%\signed.exe" vistaext stay
ping -n 35 127.0.0.1 >nul
"%TEMP%\vxhang.exe" trustlock.exe /quiet /out "%R%\hang" > "%R%\hang.txt" 2>&1
taskkill /f /im trustlock.exe >nul 2>&1
for /l %%n in (1,1,6) do (
  "%TEMP%\trustlock.exe" "%TEMP%\signed.exe" vistaext >> "%LOG%" 2>&1
  if "!errorlevel!"=="0" (set /a P+=1) else set /a F+=1
)
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: %P% passed, %F% failed
(echo done)>COM1
shutdown /s /t 5 /f
