@echo off
rem Uninstalling after something (an antivirus) took vxauto.exe away: programs start again, .msi files open with Windows'
rem own command, Explorer's entries are gone, and what another tool wrote stays.
rem   tests/vm/plant/build.sh; vmq.sh uninst tests/vm/cases/uninst-noauto.cmd <vm,...> out/dist/VistaExtSetup.exe out/plant/x86
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
set "IFEO=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options"
set "MSI=HKLM\SOFTWARE\Classes\Msi.Package\shell\Open\command"
set "VX=%ProgramFiles%\VistaExt"
reg query "%MSI%" /ve > C:\msi0.txt
rem two programs, one of which another tool has settings for already
md C:\un
copy /y "%S%\x86\victim.exe" C:\un\alone.exe >nul
copy /y "%S%\x86\victim.exe" C:\un\shared.exe >nul
reg add "%IFEO%\shared.exe" /v GlobalFlag /t REG_DWORD /d 0x20 /f >nul
reg add "%IFEO%\shared.exe" /v OtherTool /t REG_SZ /d keep /f >nul
reg add "%IFEO%\notours.exe" /v Debugger /t REG_SZ /d "C:\tools\dbg.exe" /f >nul
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
"%VX%\vxctl.exe" add C:\un\alone.exe >> "%LOG%" 2>&1
"%VX%\vxctl.exe" add C:\un\shared.exe >> "%LOG%" 2>&1
rem (a program made for a newer Windows is started through vxrun: the same marks as ifeo_set writes)
reg add "%IFEO%\newer.exe" /v VistaExt /t REG_DWORD /d 1 /f >nul
reg add "%IFEO%\newer.exe" /v VistaExtSetDebugger /t REG_DWORD /d 1 /f >nul
reg add "%IFEO%\newer.exe" /v Debugger /t REG_SZ /d "\"%VX%\vxrun.exe\" \"newer.exe\"" /f >nul
reg add "%IFEO%\newer.exe" /v GlobalFlag /t REG_DWORD /d 0x100 /f >nul
reg add "%IFEO%\newer.exe" /v VerifierDlls /t REG_SZ /d "other.dll vxload.dll" /f >nul
>> "%LOG%" echo --- before
reg query "%IFEO%\alone.exe" >> "%LOG%" 2>&1
reg query "%IFEO%\shared.exe" >> "%LOG%" 2>&1
reg query "%MSI%" /ve >> "%LOG%" 2>&1
C:\un\alone.exe > C:\o.txt
find /i "kernelvx.dll=C:\Windows" C:\o.txt >nul && call :ok "before: it runs with VistaExt" || call :bad "before: it runs with VistaExt"
sc stop VistaExtAuto >nul
ping -n 6 127.0.0.1 >nul
taskkill /f /im vxauto.exe >nul 2>&1
del /f /q "%VX%\vxauto.exe"
if exist "%VX%\vxauto.exe" call :bad "vxauto.exe could not be deleted: the test is worth nothing"
copy /y "%VX%\uninstall.cmd" C:\un.cmd >nul
cmd /c ""%VX%\uninstall.cmd" /quiet" >> "%LOG%" 2>&1
>> "%LOG%" echo --- after
reg query "%IFEO%\alone.exe" >> "%LOG%" 2>&1
reg query "%IFEO%\shared.exe" >> "%LOG%" 2>&1
reg query "%IFEO%\newer.exe" >> "%LOG%" 2>&1
reg query "%MSI%" /ve > C:\msi1.txt
type C:\msi1.txt >> "%LOG%"
reg query "%IFEO%\alone.exe" >nul 2>&1 && call :bad "the program's entry is gone" || call :ok "the program's entry is gone"
C:\un\alone.exe > C:\o.txt 2>&1
if !errorlevel!==0 (call :ok "the program starts") else call :bad "the program starts (!errorlevel!)"
C:\un\shared.exe > C:\o.txt 2>&1
if !errorlevel!==0 (call :ok "the one with another tool's settings starts") else call :bad "the one with another tool's settings starts (!errorlevel!)"
reg query "%IFEO%\shared.exe" /v GlobalFlag 2>nul | find "0x20" >nul && call :ok "the other tool's flag is as it was" || call :bad "the other tool's flag is as it was"
reg query "%IFEO%\shared.exe" /v OtherTool >nul 2>&1 && call :ok "the other tool's value is there" || call :bad "the other tool's value is there"
reg query "%IFEO%\shared.exe" 2>nul | find /i "vxload" >nul && call :bad "no vxload.dll in it" || call :ok "no vxload.dll in it"
reg query "%IFEO%\newer.exe" /v Debugger >nul 2>&1 && call :bad "vxrun is not started any more" || call :ok "vxrun is not started any more"
reg query "%IFEO%\newer.exe" /v VerifierDlls 2>nul | find "other.dll" >nul && call :ok "another verifier DLL in the list stays" || call :bad "another verifier DLL in the list stays"
reg query "%IFEO%\newer.exe" /v VerifierDlls 2>nul | find "vxload" >nul && call :bad "... without vxload.dll" || call :ok "... without vxload.dll"
reg query "%IFEO%\notours.exe" /v Debugger >nul 2>&1 && call :ok "an entry that is not VistaExt's stays" || call :bad "an entry that is not VistaExt's stays"
fc C:\msi0.txt C:\msi1.txt >nul && call :ok ".msi files open with the command from before" || call :bad ".msi files open with the command from before"
for %%k in (exefile\shell\VistaExtRun exefile\shell\VistaExt exefile\shell\VistaExtUses Directory\shell\VistaExt Directory\shell\VistaExtUses exefile\shellex\PropertySheetHandlers\VistaExt lnkfile\shellex\PropertySheetHandlers\VistaExt) do (
  reg query "HKLM\SOFTWARE\Classes\%%k" >nul 2>&1 && call :bad "Explorer: %%k is gone" || call :ok "Explorer: %%k is gone"
)
reg query HKLM\SOFTWARE\VistaExt >nul 2>&1 && call :bad "VistaExt's settings are gone" || call :ok "VistaExt's settings are gone"
>> "%LOG%" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
exit /b 0
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
exit /b 0
