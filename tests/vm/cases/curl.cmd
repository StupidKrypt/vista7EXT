@echo off
rem libcurl with Windows' TLS (Schannel) in a program VistaExt runs: \vxvm\curl holds curltest.exe
rem (tests/curl/curltest.c) and a program's libcurl.dll with what it needs. VX_VM_NET=1.
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
ver > "%LOG%"
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
ver | find "6.0." >nul && "%ProgramFiles%\VistaExt\vxctl.exe" runtimes get > "%R%\runtimes.txt" 2>&1
xcopy /e /i /q /y "%CDR%\vxvm\curl" C:\curltest >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /force C:\curltest\curltest.exe > "%R%\patch.txt" 2>&1
set VX_TRACE=1
C:\curltest\curltest.exe https://obsproject.com/obs2_update/win-capture/v1/package.json https://www.google.com/ https://github.com/ https://www.cloudflare.com/ https://www.microsoft.com/ >> "%LOG%" 2>&1
set BAD=!errorlevel!
set /a OK=5-BAD
>> "%LOG%" echo RESULT: %OK% passed, %BAD% failed
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
(echo done)>COM1
shutdown /s /t 3 /f
