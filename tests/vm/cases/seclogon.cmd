@echo off
rem What the Secondary Logon service's job allows a program (tests/vm/seclogon/seclogon.c), and
rem VistaExt's CreateProcessWithTokenW on Vista and 7: files VistaExtSetup.exe seclogon.exe
setlocal enableextensions enabledelayedexpansion
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
set /a OK=0, BAD=0
ver > "%LOG%"
set "T=%SystemDrive%\vxsec"
md "%T%"
icacls "%T%" /grant *S-1-5-32-545:(OI)(CI)F >nul 2>&1
copy /y "%~1\vxvm\seclogon.exe" "%T%\" >nul
echo ### Windows alone>> "%LOG%"
"%T%\seclogon.exe" "%T%\plain.txt"
type "%T%\plain.txt" >> "%LOG%"
start "" /wait "%~1\vxvm\VistaExtSetup.exe" /quiet
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 "%T%\seclogon.exe" >nul
echo ### with VistaExt>> "%LOG%"
"%T%\seclogon.exe" "%T%\vx.txt"
type "%T%\vx.txt" >> "%LOG%"
call :count "in a job of its own 1" 3 "a child of each program gets a job of its own"
call :count "integrity 0x2000, administrator 0" 1 "an ordinary user's token: medium integrity, no administrator"
call :count "administrator 0" 2 "no administrator's rights for a token without them"
call :count "administrator 1" 1 "this program's own token: its own rights"
echo RESULT: !OK! passed, !BAD! failed>> "%LOG%"
shutdown /s /t 3 /f
exit /b
:count
set "N=0"
for /f %%n in ('findstr /c:%1 "%T%\vx.txt" ^| find /c /v ""') do set "N=%%n"
if !N! GEQ %2 (set /a OK+=1 & echo ok   %~3>> "%LOG%") else (set /a BAD+=1 & echo FAIL %~3 ^(!N!^)>> "%LOG%")
goto :eof
