@echo off
rem DirectComposition as Discord's Phoenix client, Zed and Qt 6 use it (tests/dcomp/dcomptest.c):
rem a swap chain without a window, shown by a visual tree, read back from the screen.
rem First without VistaExt (Vista and 7: nothing to test; 8 and 8.1: what
rem Windows' own does), then run by VistaExt. The VMs have no 3D driver: Direct3D is
rem Microsoft's WARP there, and on Vista and 7 the desktop is not composed, so
rem transparency is only seen on 8 and 8.1 (or a real PC).
rem   tests/dcomp/build.sh out/dcomptest
rem   tests/vm/case.sh dcomp vista64,vista32,win7x64,win7x86,win8x64,win81x64 out/dcomptest out/dist/VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
ver > "%LOG%"
for %%d in (dxgi d3d11 d3d10warp dcomp) do for /f "tokens=2 delims==" %%a in ('wmic datafile where "name='%SystemDrive%\\Windows\\System32\\%%d.dll'" get version /format:list 2^>nul ^| find "="') do >> "%LOG%" echo %%d.dll %%a
rem Windows 8.0 starts with the Start screen, which covers every window: to the desktop, as Windows key + D
ver | findstr /c:"6.2." >nul || goto :desktop
rem (this script starts before the Start screen is there)
ping -n 46 127.0.0.1 >nul
"%CDR%\vxvm\bin\x86\vmui.exe" desktop
ping -n 6 127.0.0.1 >nul
:desktop
2>nul >COM1 echo SHOT desktop
ping -n 4 127.0.0.1 >nul
rem Windows 7 in a VM with a 3D driver (WDDM): Aero on, so that transparency is tested too; drawn by Microsoft's software device
ver | findstr /c:"6.1." >nul || goto :aero
reg query "HKLM\SOFTWARE\Oracle\VirtualBox Guest Additions" >nul 2>&1 || goto :aero
reg add HKCU\Software\Microsoft\Windows\DWM /v Composition /t REG_DWORD /d 1 /f >nul
reg add HKCU\Software\Microsoft\Windows\DWM /v CompositionPolicy /t REG_DWORD /d 2 /f >nul
reg add HKLM\Software\Microsoft\Windows\DWM /v UseMachineCheck /t REG_DWORD /d 0 /f >nul
net stop uxsms >nul
net start uxsms >nul
set DCOMP_WARP=1
ping -n 9 127.0.0.1 >nul
:aero
set /a OK=0, BAD=0
set "ARCHS=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCHS=x64 x86"
for %%a in (%ARCHS%) do (
    >> "%LOG%" echo ### %%a, without VistaExt
    "%CDR%\vxvm\dcomptest\%%a\dcomptest.exe" >> "%LOG%" 2>&1
)
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
mkdir C:\dcomptest
xcopy /s /i /q /y "%CDR%\vxvm\dcomptest" C:\dcomptest >nul
for %%a in (%ARCHS%) do (
    "%ProgramFiles%\VistaExt\vxpatch.exe" /force C:\dcomptest\%%a\dcomptest.exe >> "%R%\patch.txt" 2>&1
    >> "%LOG%" echo ### %%a, run by VistaExt
    C:\dcomptest\%%a\dcomptest.exe >> "%LOG%" 2>&1
    if errorlevel 1 (set /a BAD+=1) else set /a OK+=1
)
>> "%LOG%" echo RESULT: %OK% passed, %BAD% failed
(echo done)>COM1
shutdown /s /t 5 /f
