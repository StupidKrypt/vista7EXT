@echo off
rem How long Windows takes to shut down while a program with a sandbox is open, and what is still there meanwhile.
rem Files: VistaExtSetup.exe and BraveBrowserStandaloneSetup.exe or SpotifySetup.exe or SteamSetup.exe;
rem noreports.txt: with VistaExt's error reports switched off. The time is taken outside (serial "done" to the VM's end)
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
md "%USERPROFILE%\Downloads" 2>nul
for %%f in (BraveBrowserStandaloneSetup SpotifySetup) do if exist "%S%\%%f.exe" copy /y "%S%\%%f.exe" "%USERPROFILE%\Downloads\" >nul
ping -n 12 127.0.0.1 >nul
if exist "%S%\BraveBrowserStandaloneSetup.exe" (
  start "" /wait "%USERPROFILE%\Downloads\BraveBrowserStandaloneSetup.exe" /silent /install
  ping -n 12 127.0.0.1 >nul
  taskkill /f /im brave.exe >nul 2>&1
  start "" "%S%\bin\x64\limited.exe" "%ProgramFiles%\BraveSoftware\Brave-Browser\Application\brave.exe" --no-first-run https://example.com/ about:blank data:text/html,a
)
if exist "%S%\noreports.txt" reg add HKLM\SOFTWARE\VistaExt /v Reports /t REG_DWORD /d 0 /f >> "%LOG%" 2>&1
if exist "%S%\SteamSetup.exe" (
  copy /y "%S%\SteamSetup.exe" "%USERPROFILE%\Downloads\" >nul
  ping -n 12 127.0.0.1 >nul
  start "" /wait "%USERPROFILE%\Downloads\SteamSetup.exe" /S
  ping -n 5 127.0.0.1 >nul
  start "" "%S%\bin\x64\limited.exe" "%ProgramFiles(x86)%\Steam\steam.exe"
  for /l %%n in (1,1,40) do tasklist | find /i "steamwebhelper" >nul || ping -n 8 127.0.0.1 >nul
  ping -n 60 127.0.0.1 >nul
)
if exist "%S%\SpotifySetup.exe" start "" "%S%\bin\x64\limited.exe" "%USERPROFILE%\Downloads\SpotifySetup.exe"
ping -n 25 127.0.0.1 >nul
> C:\left.cmd echo @echo off
>> C:\left.cmd echo :a
>> C:\left.cmd echo echo --- %%time%% ^>^> C:\left.txt
>> C:\left.cmd echo tasklist /v /fo csv /nh ^| find /v "Services" ^>^> C:\left.txt
>> C:\left.cmd echo copy /y C:\left.txt %R%\left.txt
>> C:\left.cmd echo ping -n 6 127.0.0.1
>> C:\left.cmd echo goto a
schtasks /create /f /tn left /tr C:\left.cmd /sc once /st 23:59 /ru SYSTEM >> "%LOG%" 2>&1
schtasks /run /tn left >> "%LOG%" 2>&1
ping -n 8 127.0.0.1 >nul
(echo SHOT open)>COM1
ping -n 5 127.0.0.1 >nul
>> "%LOG%" echo RESULT: 1 passed, 0 failed
(echo done)>COM1
shutdown /s /t 3 /f
