@echo off
rem What this VM is: build, service pack, architecture, updates, virtual GPU
rem and what Direct3D makes of it, runtimes, root certificates.
rem   tests/vm/vm.sh run <vm> tests/vm/cases/inventory.cmd out/kitbuild/bin-hw
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
if not defined R (
    (echo no results disk)>COM1
    shutdown /s /t 5 /f
    exit /b 1
)
set "LOG=%R%\results.txt"
set "OSA=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "OSA=x64"
set "CV=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion"
> "%LOG%" ver
>> "%LOG%" echo architecture: %OSA%
for %%v in (ProductName CSDVersion BuildLabEx CurrentBuildNumber UBR InstallationType) do (
    for /f "tokens=2*" %%a in ('reg query "%CV%" /v %%v 2^>nul ^| find "REG_"') do >> "%LOG%" echo %%v: %%b
)
for %%f in (ntdll.dll kernel32.dll win32k.sys dxgi.dll d3d11.dll d3d10_1.dll schannel.dll bcrypt.dll msi.dll drivers\dxgkrnl.sys) do (
    for /f "tokens=2 delims==" %%a in ('wmic datafile where "name='%SystemDrive%\\Windows\\System32\\%%f'" get version /format:list 2^>nul ^| find "="') do >> "%LOG%" echo file %%f: %%a
)
wmic path win32_videocontroller get name,driverversion,adapterram,currenthorizontalresolution,currentverticalresolution /format:list | find "=" >> "%LOG%"
wmic cpu get name /format:list | find "=" >> "%LOG%"
wmic computersystem get totalphysicalmemory /format:list | find "=" >> "%LOG%"
wmic qfe get hotfixid /format:list 2>nul | find "KB" > "%R%\updates.txt"
for /f %%n in ('find /c "KB" ^< "%R%\updates.txt"') do >> "%LOG%" echo updates installed: %%n
"%CDR%\vxvm\bin-hw\%OSA%\vxhwcheck.exe" updates >> "%LOG%" 2>&1
"%CDR%\vxvm\bin-hw\%OSA%\vxhwcheck.exe" dlls > "%R%\dlls.txt" 2>&1
reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall" /s /f "DisplayName" 2>nul | find "DisplayName" > "%R%\programs.txt"
if "%OSA%"=="x64" reg query "HKLM\SOFTWARE\Wow6432Node\Microsoft\Windows\CurrentVersion\Uninstall" /s /f "DisplayName" 2>nul | find "DisplayName" >> "%R%\programs.txt"
reg query "HKLM\SOFTWARE\Microsoft\NET Framework Setup\NDP" /s 2>nul | findstr /r "HKEY Version Release" > "%R%\dotnet.txt"
certutil -store Root 2>nul | findstr /c:"Subject:" > "%R%\roots.txt"
for /f %%n in ('find /c "Subject" ^< "%R%\roots.txt"') do >> "%LOG%" echo root certificates: %%n
start "" /wait dxdiag /whql:off /t "%R%\dxdiag.txt"
for /l %%k in (1,1,24) do if not exist "%R%\dxdiag.txt" ping -n 6 127.0.0.1 >nul
findstr /c:"DDI Version" /c:"Driver Model" /c:"Feature Levels" /c:"D3D9 Overlay" /c:"Direct3D Acceleration" /c:"DirectX Version" /c:"Card name" "%R%\dxdiag.txt" >> "%LOG%"
2>nul >COM1 echo SHOT desktop
ping -n 4 127.0.0.1 >nul
>> "%LOG%" echo RESULT: 1 passed, 0 failed
(echo done)>COM1
shutdown /s /t 5 /f
