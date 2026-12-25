@echo off
rem ShareX as a person installs and starts it: its setup from Downloads, then its window for two minutes.
rem   VX_VM_NET=1 VX_VM_MEM=6144 VX_VM_SMP=6 vmq.sh sharex tests/vm/cases/sharex.cmd <64-bit vm,...> VistaExtSetup.exe ShareX-22.5.0-setup-x64.exe [its portable folder]
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
reg add HKCU\Software\Microsoft\Windows\CurrentVersion\EOSNotify /v DiscontinueEOS /t REG_DWORD /d 1 /f >nul 2>&1
taskkill /f /im EOSNotify.exe >nul 2>&1
"%S%\bin\x64\vmui.exe" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 25 127.0.0.1 >nul
rem (a quiet install does not start the tray icon, which reads the boxes that refuse this Windows; the normal one does)
start "" "%ProgramFiles%\VistaExt\vxtray.exe"
md "%USERPROFILE%\Downloads" 2>nul
for %%f in ("%S%\ShareX-*setup*.exe") do copy /y "%%f" "%USERPROFILE%\Downloads\sharex-setup.exe" >nul
ping -n 10 127.0.0.1 >nul
set "X=%ProgramFiles%\ShareX\ShareX.exe"
rem The first start says that this Windows is not supported. VistaExt sees the box, and from then on the setup is told
rem Windows 10 ("Start it again"). (With /VERYSILENT /SUPPRESSMSGBOXES there is no box to see.)
for %%n in (1 2) do if not exist "%X%" (
  start "" "%USERPROFILE%\Downloads\sharex-setup.exe" /SILENT /NORESTART /NORUN /LOG="%R%\setup-log%%n.txt"
  ping -n 16 127.0.0.1 >nul
  (echo SHOT setup%%n)>COM1
  "%S%\bin\x64\vmui.exe" list > "%R%\windows%%n.txt" 2>&1
  if %%n==1 (taskkill /f /im sharex-setup.tmp & ping -n 5 127.0.0.1) >nul 2>&1
  if %%n==2 for /l %%k in (1,1,30) do if not exist "%ProgramFiles%\ShareX\unins000.exe" ping -n 7 127.0.0.1 >nul
)
ping -n 20 127.0.0.1 >nul
taskkill /f /im sharex-setup.tmp >nul 2>&1
if exist "%X%" (call :ok "it installs") else (
  call :bad "it does not install: its portable copy instead"
  for /d %%d in ("%S%\ShareX-*portable*") do xcopy "%%d" "%ProgramFiles%\ShareX\" /e /i /q /y >nul
)
ping -n 40 127.0.0.1 >nul
start "" "%X%"
for %%n in (1 2 3 4) do (
  ping -n 31 127.0.0.1 >nul
  taskkill /f /im EOSNotify.exe >nul 2>&1
  (echo SHOT sharex%%n)>COM1
  tasklist /v /fi "imagename eq ShareX.exe" >> "%LOG%"
)
tasklist | find /i "ShareX.exe" >nul && (call :ok "it runs after two minutes") || call :bad "it has ended"
rem ---- its work: pictures of the screen, taken from its command line as its hotkeys do it (the welcome page first)
"%S%\bin\x64\vmui.exe" list > "%R%\windows-run.txt" 2>&1
"%S%\bin\x64\vmui.exe" close "Welcome to ShareX" >nul 2>&1
ping -n 11 127.0.0.1 >nul
for %%c in (PrintScreen ActiveWindow PrintScreen) do (
  "%X%" -%%c
  ping -n 13 127.0.0.1 >nul
)
(echo SHOT work)>COM1
ping -n 4 127.0.0.1 >nul
set /a PICS=0
for /r "%USERPROFILE%\Documents\ShareX" %%p in (*.png *.jpg) do (set /a PICS+=1 & copy /y "%%p" "%R%\" >nul)
if !PICS! geq 3 (call :ok "it takes pictures of the screen: !PICS!") else call :bad "it takes pictures of the screen: !PICS! of 3"
dir /s /b "%USERPROFILE%\Documents\ShareX" > "%R%\its-files.txt" 2>&1
rem ---- and again after it was closed
taskkill /im ShareX.exe >nul 2>&1
ping -n 6 127.0.0.1 >nul
taskkill /f /im ShareX.exe >nul 2>&1
start "" "%X%"
ping -n 25 127.0.0.1 >nul
(echo SHOT again)>COM1
"%S%\bin\x64\vmui.exe" list > "%R%\windows-again.txt" 2>&1
tasklist | find /i "ShareX.exe" >nul && (call :ok "it starts again") || call :bad "it does not start again"
:end
"%ProgramFiles%\VistaExt\vxctl.exe" uses "%ProgramFiles%\ShareX" "%R%\uses.txt" >nul 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\diag\" /e /i /q /y >nul 2>&1
xcopy "%USERPROFILE%\Documents\ShareX\Logs" "%R%\sharexlogs\" /e /i /q /y >nul 2>&1
wevtutil qe Application /c:20 /rd:true /f:text > "%R%\events.txt" 2>&1
>> "%LOG%" echo RESULT: %OKN% passed, %BAD% failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
goto :eof
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
