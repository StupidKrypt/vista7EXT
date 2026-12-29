@echo off
rem A setup made for Windows 7 to 8.1 on Vista: it calls Windows 10 too new and Vista too old, by its own words. Opened again and again
rem as a user would, until it goes on: VistaExt should find the version in between by itself. (Multi Theft Auto's own setup for 7 to 8.1.
rem Only the setup: the game is left alone, and its anti-cheat refuses a PC with VistaExt.)
rem   vmq.sh twover tests/vm/cases/twover.cmd vista32,vista64 VistaExtSetup.exe mtasa_maetro-1.6.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
set "UI=%S%\bin\x86\vmui.exe"
start "" /wait "%S%\VistaExtSetup.exe" /quiet
start "" "%ProgramFiles%\VistaExt\vxtray.exe"
call :wait 10
set "D=%USERPROFILE%\Downloads"
if not exist "%D%" md "%D%"
copy "%S%\mtasa_maetro-1.6.exe" "%D%" >nul
set "GOES="
for /l %%n in (1,1,5) do if not defined GOES (
  start "" "%D%\mtasa_maetro-1.6.exe"
  call :wait 25
  taskkill /f /im iexplore.exe >nul 2>&1
  (echo SHOT try%%n)>COM1
  rem (its web page would get the key)
  "%UI%" list > "%R%\try%%n.txt" 2>&1
  >> "%LOG%" echo -- try %%n
  findstr /i "Installer Setup Language Next" "%R%\try%%n.txt" >> "%LOG%"
  findstr /i /c:"&Next" /c:"Installer Language" "%R%\try%%n.txt" >nul && set "GOES=%%n"
  if not defined GOES ("%UI%" key "MTA:SA" 13)
  call :wait 12
  reg query HKLM\SOFTWARE\VistaExt\Layers >> "%LOG%" 2>&1
  reg query HKLM\SOFTWARE\VistaExt\TooNew >> "%LOG%" 2>&1
)
if defined GOES (set /a OK+=1 & >> "%LOG%" echo ok   the setup goes on, try !GOES!) else (set /a BAD+=1 & >> "%LOG%" echo FAIL the setup still refuses)
taskkill /f /im mtasa_maetro-1.6.exe >nul 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
