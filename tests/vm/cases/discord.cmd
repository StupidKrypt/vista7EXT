@echo off
rem Discord as a user has it: its setup from Downloads, up to the sign-in window; are its pages in
rem Chromium's sandbox (sbxlist.c), does it stay, does it come back after it was closed? Network:
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh discord tests/vm/cases/discord.cmd <vm,...> VistaExtSetup.exe DiscordSetup.exe sbxlist.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "V=%S%\bin\x64\vmui.exe"
set /a OK=0, BAD=0
> "%LOG%" ver
"%V%" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
>> "%LOG%" echo VistaExtSetup: !errorlevel!
if not exist "%USERPROFILE%\Downloads" md "%USERPROFILE%\Downloads"
copy /y "%S%\DiscordSetup.exe" "%USERPROFILE%\Downloads\" >nul
call :wait 25
start "" "%USERPROFILE%\Downloads\DiscordSetup.exe"
for /l %%n in (1,1,9) do (call :wait 20 & (echo SHOT a%%n)>COM1)
call :look first
taskkill /f /im Discord.exe >nul 2>&1
call :wait 8
for /d %%d in ("%LOCALAPPDATA%\Discord\app-*") do set "A=%%d"
start "" "%LOCALAPPDATA%\Discord\Update.exe" --processStart Discord.exe
for /l %%n in (1,1,5) do (call :wait 18 & (echo SHOT b%%n)>COM1)
call :look again
dir /s /b "%LOCALAPPDATA%\Discord" > "%R%\files.txt" 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%APPDATA%\discord\logs" "%R%\dlogs\" /e /i /q /y >nul 2>&1
wevtutil qe Application /c:60 /rd:true /f:text > "%R%\events-app.txt" 2>nul
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:look
"%V%" list > "%R%\windows-%1.txt" 2>&1
"%S%\sbxlist-x64.exe" Discord.exe > "%R%\kids-%1.txt" 2>&1
type "%R%\kids-%1.txt" >> "%LOG%"
findstr /c:"Chrome_WidgetWin_1" "%R%\windows-%1.txt" >nul && (set /a OK+=1 & >> "%LOG%" echo ok   %1: Discord's window is there) || (set /a BAD+=1 & >> "%LOG%" echo FAIL %1: no window of Discord)
rem Discord starts its own window without a sandbox ("sandbox: !1" in its core.asar, on every Windows);
rem VistaExt must not switch it off for all of Discord: then the first process has the switch
findstr /r /c:" browser .*box=" /c:" browser " "%R%\kids-%1.txt" >nul || (set /a BAD+=1 & >> "%LOG%" echo FAIL %1: no process of Discord)
findstr /r /c:" browser .*NOSANDBOX" "%R%\kids-%1.txt" >nul && (set /a BAD+=1 & >> "%LOG%" echo FAIL %1: the sandbox is switched off for all of Discord) || (set /a OK+=1 & >> "%LOG%" echo ok   %1: no switch against the sandbox)
findstr /r /c:" gpu-process .*box=no" /c:" utility .*box=no" "%R%\kids-%1.txt" >> "%LOG%"
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
