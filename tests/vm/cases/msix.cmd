@echo off
rem Windows 10's packages with VistaExt: test packages (signed by a maker this PC knows, forged, unknown), and Claude's own,
rem installed, started for 5 minutes, removed. First: python3 tests/msix/make.py out/msixvm <a small x64 or x86 program>
rem   VX_VM_NET=1 VX_VM_MEM=6144 VX_VM_SMP=6 vmq.sh msix tests/vm/cases/msix.cmd <vm,...> VistaExtSetup.exe out/msixvm [claude.msix]
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
taskkill /f /im EOSNotify.exe >nul 2>&1
set OK=0& set BAD=0
set "VMUI=%S%\bin\x64\vmui.exe"
if not "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "VMUI=%S%\bin\x86\vmui.exe"
"%VMUI%" res 1280 1024 >nul 2>&1
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 15 127.0.0.1 >nul
set "FIX=%ProgramFiles%\VistaExt\msifix.exe"
set "APPS=%ProgramFiles%\VistaExt Apps"
set "UN=HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VistaExt."
rem ---- the test packages: the maker's certificate is a trusted root here, the stranger's is not
certutil -addstore Root "%S%\msixvm\maker.cer" >nul 2>&1
certutil -addstore Root "%S%\msixvm\other.cer" >nul 2>&1
set "P=stored.msix"
if "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "P=good.msix"
call :pack %P% 0
if "%P%"=="good.msix" (call :there "%APPS%\Test.Maker\bin\my prog.exe" & call :pack newer.msix 0 & call :there "%APPS%\Test.Maker\new.txt")
call :pack all.msixbundle 0
for %%f in (oldsign forged forged2 wrongpub changed broken short stranger unsigned up0 up2 up4 store arm) do call :pack %%f.msix 1
reg query HKCR\.msix /ve 2>nul | find "VistaExt.Package" >nul
if errorlevel 1 (call :bad ".msix files are opened by VistaExt") else call :good ".msix files are opened by VistaExt"
rem ---- a real one
if not exist "%S%\claude.msix" goto end
if not "%PROCESSOR_ARCHITECTURE%"=="AMD64" goto end
"%FIX%" /package "%S%\claude.msix" /quiet > "%R%\claude.txt" 2>&1
set E=!ERRORLEVEL!
if not !E!==0 (
    call :bad "Claude's package is accepted, its signer known (!E!)"
    "%FIX%" /package "%S%\claude.msix" /quiet /unknownsigner >> "%R%\claude.txt" 2>&1
) else call :good "Claude's package is accepted, its signer known"
call :there "%APPS%\Claude\app\claude.exe"
rem (the service sets it up)
ping -n 31 127.0.0.1 >nul
for /l %%n in (1,1,2) do (
    start "" "%ProgramData%\Microsoft\Windows\Start Menu\Programs\Claude.lnk"
    ping -n 61 127.0.0.1 >nul
    taskkill /f /im EOSNotify.exe >nul 2>&1
    ping -n 3 127.0.0.1 >nul
    (echo SHOT claude%%n)>COM1
    ping -n 4 127.0.0.1 >nul
    if %%n==2 ping -n 241 127.0.0.1 >nul
    (echo SHOT claude%%nlast)>COM1
    ping -n 4 127.0.0.1 >nul
    "%VMUI%" list > "%R%\windows%%n.txt" 2>&1
    tasklist > "%R%\tasks%%n.txt"
    find /i "claude.exe" "%R%\tasks%%n.txt" >nul
    if errorlevel 1 (call :bad "start %%n: Claude runs") else call :good "start %%n: Claude runs"
    find /i "Claude" "%R%\windows%%n.txt" >nul
    if errorlevel 1 (call :bad "start %%n: it has a window") else call :good "start %%n: it has a window"
    if %%n==2 (
        "%APPS%\msifix.exe" /removepackage Claude /quiet
        if errorlevel 1 (call :good "removing it while it runs is refused") else call :bad "removing it while it runs is refused"
        call :there "%APPS%\Claude\app\claude.exe"
    )
    taskkill /f /im claude.exe >nul 2>&1
    ping -n 6 127.0.0.1 >nul
)
start "" /wait "%APPS%\msifix.exe" /removepackage Claude /quiet
if exist "%APPS%\Claude" (call :bad "Claude is removed") else call :good "Claude is removed"
xcopy "%APPDATA%\Claude\logs" "%R%\claudelogs\" /e /i /q /y >nul 2>&1
xcopy "%LOCALAPPDATA%\Claude\logs" "%R%\claudelogs\" /e /i /q /y >nul 2>&1
:end
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:pack
start "" /wait "%FIX%" /package "%S%\msixvm\%1" /quiet
set E=!ERRORLEVEL!
if %2==0 (if !E!==0 (call :good "%1 is installed") else call :bad "%1 is installed, not !E!") else if !E!==0 (call :bad "%1 is refused") else call :good "%1 is refused"
exit /b
:there
if exist %1 (call :good "%~1 is there") else call :bad "%~1 is there"
exit /b
:good
set /a OK+=1
>> "%LOG%" echo ok   %~1
exit /b
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
exit /b
