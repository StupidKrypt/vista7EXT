@echo off
rem CEF 109 (Steam's on Windows 7) with its sandbox: without VistaExt, with it, and with it told the real Windows.
rem Files: t.html (any page with text) VistaExtSetup.exe vxdbg-x64.exe and the folder Release of cef_binary_109..._windows64_client
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
"%S%\bin\x64\vmui.exe" res 1280 1024 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
taskkill /f /im EOSNotify.exe >nul 2>&1
set "D=C:\Program Files\CefTest"
xcopy "%S%\Release" "%D%\" /e /i /q /y >nul
copy /y "%S%\t.html" C:\t.html >nul
set "URL=file:///C:/t.html"
start "" "%S%\bin\x64\limited.exe" "%D%\cefclient.exe" --url="%URL%"
ping -n 14 127.0.0.1 >nul
taskkill /f /im EOSNotify.exe >nul 2>&1
(echo SHOT plain)>COM1
ping -n 3 127.0.0.1 >nul
taskkill /f /im cefclient.exe >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
"%ProgramFiles%\VistaExt\vxctl.exe" add "%D%\cefclient.exe" >> "%LOG%" 2>&1
ping -n 4 127.0.0.1 >nul
set "K=HKLM\SOFTWARE\VistaExt\Layers"
start "" "%S%\bin\x64\limited.exe" "%D%\cefclient.exe" --url="%URL%"
ping -n 14 127.0.0.1 >nul
taskkill /f /im EOSNotify.exe >nul 2>&1
(echo SHOT with)>COM1
ping -n 3 127.0.0.1 >nul
taskkill /f /im cefclient.exe >nul 2>&1
start "" "%D%\cefclient.exe" --url="%URL%"
ping -n 14 127.0.0.1 >nul
(echo SHOT admin)>COM1
ping -n 3 127.0.0.1 >nul
taskkill /f /im cefclient.exe >nul 2>&1
set VX_TRACE=1
set VXDBG_LOADS=1
"%S%\vxdbg-x64.exe" 12 "%D%\cefclient.exe" --url="%URL%" --enable-logging=stderr > "%R%\debug.txt" 2>&1
taskkill /f /im cefclient.exe >nul 2>&1
reg query "%K%" >> "%LOG%" 2>&1
"%ProgramFiles%\VistaExt\vxctl.exe" config "%D%\cefclient.exe" --ver REAL >> "%LOG%" 2>&1
start "" "%S%\bin\x64\limited.exe" "%D%\cefclient.exe" --url="%URL%"
ping -n 14 127.0.0.1 >nul
taskkill /f /im EOSNotify.exe >nul 2>&1
(echo SHOT real)>COM1
ping -n 3 127.0.0.1 >nul
taskkill /f /im cefclient.exe >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
set F=0
for /f %%c in ('find "cefclient.exe" ^< "%ProgramData%\VistaExt Diagnostics\programs.log" ^| find /c "(0x80000003)"') do set F=%%c
if !F!==0 (>> "%LOG%" echo RESULT: 1 passed, 0 failed) else (>> "%LOG%" echo !F! crashed& >> "%LOG%" echo RESULT: 0 passed, 1 failed)
(echo done)>COM1
shutdown /s /t 3 /f
