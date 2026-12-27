@echo off
rem Do Bun programs end by themselves? Files: VistaExtSetup.exe opencode-cli.exe hello.js again.js stop.js; 64-bit only
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
md C:\bp 2>nul
copy /y "%S%\*.js" C:\bp >nul
copy /y "%S%\opencode-cli.exe" C:\bp >nul
"%ProgramFiles%\VistaExt\vxctl.exe" add C:\bp >nul 2>&1
set BUN_BE_BUN=1
cd /d C:\bp
for %%h in (hello stop again) do for %%w in (file console) do (
  if %%w==file (start "" /b cmd /c "C:\bp\opencode-cli.exe run C:\bp\%%h.js > C:\bp\%%h-%%w.txt 2>&1") else (start "" cmd /c "C:\bp\opencode-cli.exe run C:\bp\%%h.js")
  ping -n 12 127.0.0.1 >nul
  tasklist /fi "imagename eq opencode-cli.exe" | find "opencode-cli" >nul && (set /a BAD+=1 & >> "%LOG%" echo FAIL %%h %%w: still runs) || (set /a OK+=1 & >> "%LOG%" echo ok   %%h %%w: ended)
  if %%w==file type C:\bp\%%h-%%w.txt >> "%LOG%"
  tasklist /v > "%R%\tasks-%%h-%%w.txt"
  tasklist /m /fi "imagename eq opencode-cli.exe" > "%R%\mods-%%h-%%w.txt"
  (echo SHOT %%h-%%w)>COM1
  ping -n 3 127.0.0.1 >nul
  taskkill /f /im opencode-cli.exe >nul 2>&1
)
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 3 /f
