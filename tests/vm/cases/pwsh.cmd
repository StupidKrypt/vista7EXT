@echo off
rem PowerShell 7 with a trace. Files: VistaExtSetup.exe and the folder with pwsh.exe, named pwsh; 64-bit
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
xcopy "%S%\pwsh" C:\pwsh\ /e /i /q /y >nul
"%ProgramFiles%\VistaExt\vxctl.exe" add C:\pwsh > "%R%\add.txt" 2>&1
set VX_TRACE=1
start "" /b "%S%\bin\x64\dbwin.exe" "%R%\trace.txt"
ping -n 3 127.0.0.1 >nul
C:\pwsh\pwsh.exe -NoProfile -NonInteractive -Command "$PSVersionTable.PSVersion.ToString(); [Environment]::OSVersion.VersionString; (Get-Process -Id $PID).ProcessName; 'done'" > "%R%\out.txt" 2>&1
set "E=!errorlevel!"
type "%R%\out.txt" >> "%LOG%"
find "done" "%R%\out.txt" >nul && (>> "%LOG%" echo RESULT: 1 passed, 0 failed) || (>> "%LOG%" echo exit !E! & >> "%LOG%" echo RESULT: 0 passed, 1 failed)
ping -n 3 127.0.0.1 >nul
taskkill /f /im dbwin.exe >nul 2>&1
(echo done)>COM1
shutdown /s /t 3 /f
