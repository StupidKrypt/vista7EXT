@echo off
rem opencode's desktop app with VistaExt: install it from Downloads, press Finish, does its window come up and stay?
rem Files: VistaExtSetup.exe opdesk.exe (opencode-desktop-win-x64.exe), VX_VM_NET=1 VX_VM_MEM=4096; 64-bit only
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
md "%USERPROFILE%\Downloads" 2>nul
copy /y "%S%\opdesk.exe" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe" >nul
ping -n 6 127.0.0.1 >nul
start "" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe"
ping -n 9 127.0.0.1 >nul
"%S%\bin\x64\vmui.exe" key "OpenCode Setup" 13 >> "%LOG%" 2>&1
ping -n 26 127.0.0.1 >nul
(echo SHOT installed)>COM1
"%S%\bin\x64\vmui.exe" key "OpenCode Setup" 13 >> "%LOG%" 2>&1
for /l %%n in (1,1,4) do (ping -n 21 127.0.0.1 >nul & (echo SHOT app%%n)>COM1)
"%S%\bin\x64\vmui.exe" list >> "%LOG%" 2>&1
tasklist /v | find /i "opencode" >> "%LOG%"
tasklist /fi "imagename eq opencode-desktop.exe" | find /i "opencode" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   the app runs after 80 seconds) || (set /a BAD+=1 & >>"%LOG%" echo FAIL the app runs after 80 seconds)
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
xcopy /e /i /q /y "%USERPROFILE%\.local\share\opencode\log" "%R%\oplog" >nul 2>&1
for /d %%d in ("%APPDATA%\*opencode*" "%LOCALAPPDATA%\*opencode*") do xcopy /e /i /q /y "%%d" "%R%\data\%%~nxd" >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
