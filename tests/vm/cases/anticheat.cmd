@echo off
rem A game that stops inside its own anti-cheat: the report says so, and does not advise another Windows version.
rem A program that stops in a DLL of its own gets the usual advice. (gamestop.c; the "anti-cheat" is the test's own DLL.)
rem   vmq.sh anticheat tests/vm/cases/anticheat.cmd <vm,...> VistaExtSetup.exe <folder gs: gamestop.exe stop.dll>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
set "G=%ProgramData%\VistaExt Diagnostics\errors"
start "" /wait "%S%\VistaExtSetup.exe" /quiet
md C:\game\MTA C:\plain
copy "%S%\gs\gamestop.exe" C:\game\game1.exe >nul
copy "%S%\gs\gamestop.exe" C:\plain\plain1.exe >nul
copy "%S%\gs\stop.dll" C:\game\MTA\netc.dll >nul
copy "%S%\gs\stop.dll" C:\game\other.dll >nul
copy "%S%\gs\stop.dll" C:\plain\other.dll >nul
for %%d in (game plain) do "%ProgramFiles%\VistaExt\vxctl.exe" add C:\%%d --ver WIN7 >> "%LOG%" 2>&1
call :run C:\game\game1.exe MTA\netc.dll
call :has "part of the game's anti-cheat" yes "a stop in the anti-cheat: the report says so"
call :has "told another Windows version" no "... and does not advise another version"
call :run C:\game\game1.exe other.dll
call :has "part of the game's anti-cheat" no "a stop elsewhere in the game: not put on the anti-cheat"
call :has "told another Windows version" yes "... the usual advice"
call :run C:\plain\plain1.exe other.dll
call :has "part of the game's anti-cheat" no "another program: nothing of an anti-cheat"
call :has "told another Windows version" yes "... the usual advice"
>>"%LOG%" echo RESULT: %OKN% passed, %BAD% failed
shutdown /s /t 3 /f
goto :eof
:run
if exist "%G%" rd /s /q "%G%"
start "" %1 %2
for /l %%n in (1,1,30) do (dir /s /b "%G%\report.txt" >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
ping -n 5 127.0.0.1 >nul
set /a SHOT+=1
(echo SHOT window%SHOT%)>COM1
ping -n 4 127.0.0.1 >nul
taskkill /f /im %~nx1 >nul 2>&1
taskkill /f /im vxwatch.exe >nul 2>&1
set "F="
for /f "delims=" %%f in ('dir /s /b "%G%\report.txt" 2^>nul') do set "F=%%f"
if not defined F (set /a BAD+=1& >>"%LOG%" echo FAIL no report for %1 %2) else type "!F!" >> "%R%\reports.txt"
goto :eof
:has
if not defined F goto :eof
set "Y=no"
type "%F%" | find "%~1" >nul && set "Y=yes"
if %Y%==%2 (set /a OKN+=1& >>"%LOG%" echo ok   %~3) else (set /a BAD+=1& >>"%LOG%" echo FAIL %~3)
goto :eof
