@echo off
rem opencode: its command-line program (normal and "baseline" build, made with Bun) and its desktop app, with VistaExt.
rem Files: VistaExtSetup.exe opcli opbase (folders with opencode.exe) opdesk.exe, VX_VM_NET=1 VX_VM_MEM=4096; 64-bit only
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
for %%b in (opbase) do (
    xcopy /e /i /q /y "%S%\%%b" "%ProgramFiles%\%%b" >nul
    "%ProgramFiles%\VistaExt\vxpatch.exe" /q /force "%ProgramFiles%\%%b" >> "%LOG%" 2>&1
    call :cli %%b
)
md "%USERPROFILE%\Downloads" 2>nul
if not exist "%S%\opdesk.exe" goto :fin
copy /y "%S%\opdesk.exe" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe" >nul
ping -n 6 127.0.0.1 >nul
start "" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe"
ping -n 8 127.0.0.1 >nul
(echo SHOT setup)>COM1
"%S%\bin\x64\vmui.exe" key "OpenCode Setup" 13 >> "%LOG%" 2>&1
for /l %%n in (1,1,5) do (ping -n 21 127.0.0.1 >nul & (echo SHOT desk%%n)>COM1)
"%S%\bin\x64\vmui.exe" list >> "%LOG%" 2>&1
tasklist /v | find /i "opencode" >> "%LOG%"
tasklist /v | find /i "opdesk" >> "%LOG%"
dir /b /s "%LOCALAPPDATA%\*opencode*.exe" "%ProgramFiles%\*opencode*.exe" >> "%LOG%" 2>&1
:fin
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
xcopy /e /i /q /y "%USERPROFILE%\.local\share\opencode\log" "%R%\oplog" >nul 2>&1
dir /b "%R%\diag\errors" >> "%LOG%" 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
goto :eof

:cli
set "X=%ProgramFiles%\%1\opencode.exe"
>> "%LOG%" echo == %1
call :run %1-version 40 --version
findstr /r "[0-9]\.[0-9]" "%R%\%1-version.txt" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   %1 says its version) || (set /a BAD+=1 & >>"%LOG%" echo FAIL %1 says its version)
call :run %1-help 40 --help
find /i "opencode" "%R%\%1-help.txt" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   %1 shows its help) || (set /a BAD+=1 & >>"%LOG%" echo FAIL %1 shows its help)
taskkill /f /im EOSNotify.exe >nul 2>&1
start "optui" cmd /k ""%X%" "%USERPROFILE%" & echo tui ended !errorlevel!"
ping -n 41 127.0.0.1 >nul
(echo SHOT %1-tui)>COM1
"%S%\bin\x64\vmui.exe" list >> "%LOG%" 2>&1
for %%k in (72 73) do "%S%\bin\x64\vmui.exe" key OpenCode %%k
ping -n 4 127.0.0.1 >nul
(echo SHOT %1-typed)>COM1
"%S%\bin\x64\vmui.exe" key OpenCode 13
ping -n 21 127.0.0.1 >nul
(echo SHOT %1-answer)>COM1
ping -n 3 127.0.0.1 >nul
tasklist /fi "imagename eq opencode.exe" | find /i "opencode.exe" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   %1 is still open after 40 seconds) || (set /a BAD+=1 & >>"%LOG%" echo FAIL %1 is still open after 40 seconds)
taskkill /f /im opencode.exe >nul 2>&1
taskkill /f /im WerFault.exe >nul 2>&1
goto :eof

rem <name> <seconds> <arguments>: its output into a file, stopped after that time
:run
start "" /b cmd /c ""%X%" %3 > "%R%\%1.txt" 2>&1 & call echo exit %%^^errorlevel%% >> "%R%\%1.txt""
ping -n %2 127.0.0.1 >nul
(echo SHOT %1)>COM1
ping -n 3 127.0.0.1 >nul
taskkill /f /im opencode.exe >nul 2>&1
taskkill /f /im WerFault.exe >nul 2>&1
>> "%LOG%" echo --- %1
type "%R%\%1.txt" >> "%LOG%"
goto :eof
