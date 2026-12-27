@echo off
rem A setup started from Downloads, looked at every two seconds: which windows, what they say, until it ends.
rem Files: [VistaExtSetup.exe] opdesk.exe; without VistaExtSetup.exe: this Windows alone
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
if exist "%S%\VistaExtSetup.exe" start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
dir C:\ | find "bytes free" >> "%LOG%"
md "%USERPROFILE%\Downloads" 2>nul
copy /y "%S%\opdesk.exe" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe" >nul
certutil -hashfile "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe" sha256 >> "%LOG%" 2>&1
ping -n 6 127.0.0.1 >nul
start "" "%USERPROFILE%\Downloads\opencode-desktop-win-x64.exe"
for /l %%n in (1,1,12) do (
  ping -n 2 127.0.0.1 >nul
  >> "%LOG%" echo ---- %%n !TIME!
  "%S%\bin\x64\vmui.exe" list 2>&1 | find /v "SideBar" >> "%LOG%"
  tasklist | findstr /i "opencode" >> "%LOG%"
  (echo SHOT s%%n)>COM1
)
ping -n 21 127.0.0.1 >nul
(echo SHOT end)>COM1
dir /b "%TEMP%" >> "%LOG%" 2>&1
dir /s /b "%LOCALAPPDATA%\Programs" 2>nul | find /c /v "" >> "%LOG%"
dir C:\ | find "bytes free" >> "%LOG%"
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
>> "%LOG%" echo RESULT: 0 passed, 0 failed
shutdown /s /t 3 /f
