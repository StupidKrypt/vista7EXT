@echo off
rem Steam with VistaExt, Windows signed in as a normal account (an administrator under UAC, as most people's is):
rem set up as Administrator, restart, sign in as vxuser. limited.exe only imitates such an account's rights, and
rem Chromium 109's sandbox fails with that imitation even without VistaExt.
rem Passes when the sign-in window is there and no web process crashed.
rem   VX_VM_NET=1 VX_VM_MEM=6144 VX_VM_SMP=6 vmq.sh steam-user tests/vm/cases/steam-user.cmd <vm,...> VistaExtSetup.exe SteamSetup.exe asuser.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "PF=%ProgramFiles(x86)%"
if "%PF%"=="" set "PF=%ProgramFiles%"
if /i "%USERNAME%"=="vxuser" goto user
"%S%\bin\x64\vmui.exe" res 1280 1024 >nul 2>&1
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
start "" /wait "%S%\SteamSetup.exe" /S
ping -n 12 127.0.0.1 >nul
"%S%\asuser.exe" cmd.exe /c exit >> "%LOG%" 2>&1
set "WL=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon"
reg add "%WL%" /v DefaultUserName /d vxuser /f >nul
reg add "%WL%" /v DefaultDomainName /d "%COMPUTERNAME%" /f >nul
reg add "%WL%" /v DefaultPassword /d "Vx-test-12" /f >nul
shutdown /r /t 3 /f
exit /b
:user
ping -n 20 127.0.0.1 >nul
taskkill /f /im EOSNotify.exe >nul 2>&1
>> "%LOG%" echo signed in as %USERNAME%
start "" "%PF%\Steam\Steam.exe"
set N=0
rem (its own update comes first: up to ten minutes for the window, then a minute more)
:look
ping -n 21 127.0.0.1 >nul
set /a N+=1
(echo SHOT steam!N!)>COM1
"%S%\bin\x64\vmui.exe" list > "%R%\windows.txt" 2>&1
find /i "Sign in to Steam" "%R%\windows.txt" >nul
if errorlevel 1 if !N! lss 30 goto look
ping -n 61 127.0.0.1 >nul
(echo SHOT last)>COM1
ping -n 4 127.0.0.1 >nul
"%S%\bin\x64\vmui.exe" list > "%R%\windows.txt" 2>&1
tasklist > "%R%\tasks.txt"
xcopy "%PF%\Steam\logs" "%R%\steamlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
set "P=%ProgramData%\VistaExt Diagnostics\programs.log"
set A=0& set F=0& set OK=0& set BAD=0
for /f %%c in ('find /i "steamwebhelper.exe" ^< "%P%" ^| find "started" /c') do set A=%%c
for /f %%c in ('find /i "steamwebhelper.exe" ^< "%P%" ^| find "(0xC0000005)" /c') do set /a F+=%%c
for /f %%c in ('find /i "steamwebhelper.exe" ^< "%P%" ^| find "(0x80000003)" /c') do set /a F+=%%c
>> "%LOG%" echo steamwebhelper.exe: !A! started, !F! crashed
if !F!==0 (set /a OK+=1& >> "%LOG%" echo ok   no web process crashed) else (set /a BAD+=1& >> "%LOG%" echo FAIL no web process crashed)
find /i "Sign in to Steam" "%R%\windows.txt" >nul
if errorlevel 1 (set /a BAD+=1& >> "%LOG%" echo FAIL the sign-in window is there) else (set /a OK+=1& >> "%LOG%" echo ok   the sign-in window is there)
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
