@echo off
rem Vista: Setup fetches Microsoft's newest runtimes; a setup that starts Microsoft's newest Visual C++ package gets
rem "done" from VistaExt; without the internet nothing stops. Needs VX_VM_NET=1.
rem   vmq.sh redist tests/vm/cases/redist.cmd vista32,vista64 out/dist/VistaExtSetup.exe <cache>/VC_redist.x86.exe <cache>/VC_redist.x64.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
set "VX=%ProgramFiles%\VistaExt"
set "A=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "A=x64"
md C:\rd
copy /y "%S%\VC_redist.%A%.exe" C:\rd\ >nul
C:\rd\VC_redist.%A%.exe /install /quiet /norestart
if !errorlevel!==0 (call :bad "without VistaExt Microsoft's own installs: the test shows nothing") else call :ok "without VistaExt it refuses (!errorlevel!)"
start "" /wait "%S%\VistaExtSetup.exe" /quiet /noruntimes
if exist "%SystemRoot%\System32\mscpvx.dll" (call :bad "/noruntimes fetched them") else call :ok "/noruntimes leaves them out"
ping -n 12 127.0.0.1 >nul
reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\VC_redist.%A%.exe" >> "%LOG%" 2>&1
C:\rd\VC_redist.%A%.exe /install /quiet /norestart
if !errorlevel!==0 (call :ok "with VistaExt: done") else call :bad "with VistaExt: !errorlevel!"
if exist "%SystemRoot%\System32\mscpvx.dll" (call :ok "and the runtime is there") else call :bad "but the runtime is not there"
"%VX%\vxctl.exe" runtimes status >> "%LOG%" 2>&1
C:\rd\VC_redist.%A%.exe /uninstall /quiet /norestart
call :ok "uninstalling ends (!errorlevel!)"
"%VX%\vxctl.exe" runtimes remove >nul
start "" /wait "%S%\VistaExtSetup.exe" /quiet
if exist "%SystemRoot%\System32\mscpvx.dll" (call :ok "Setup fetches them by itself") else call :bad "Setup did not fetch them"
if exist "%SystemRoot%\System32\d3dcvx.dll" (call :ok "the shader compiler, too") else call :bad "no shader compiler"
type "%ProgramData%\VistaExt\setup.log" | find /i "runtime" >> "%LOG%"
start "" /wait "%VX%\VistaExtSetup.exe" /uninstall /quiet
ping -n 8 127.0.0.1 >nul
if exist "%SystemRoot%\System32\mscpvx.dll" (call :bad "uninstalling leaves them") else call :ok "uninstalling takes them away"
reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\VC_redist.%A%.exe" >nul 2>&1 && call :bad "its entry stays" || call :ok "and their entry"
>> "%LOG%" echo RESULT: %OKN% passed, %BAD% failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:ok
set /a OKN+=1
>> "%LOG%" echo   ok    %~1
exit /b
:bad
set /a BAD+=1
>> "%LOG%" echo   FAIL  %~1
exit /b
