@echo off
rem A server in Bun (opencode's own program) is ended while a program it started still runs: is its port free again?
rem Files: VistaExtSetup.exe opencode-cli.exe srv.js again.js; 64-bit only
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
"%ProgramFiles%\VistaExt\vxctl.exe" add C:\bp >> "%LOG%" 2>&1
set BUN_BE_BUN=1
cd /d C:\bp
for %%h in (bun node detached pipe) do (
  >> "%LOG%" echo ==== %%h
  start "" cmd /c "C:\bp\opencode-cli.exe run C:\bp\srv.js %%h > C:\bp\srv-%%h.txt 2>&1"
  ping -n 9 127.0.0.1 >nul
  type C:\bp\srv-%%h.txt >> "%LOG%"
  netstat -ano > C:\bp\net.txt
  find ":28894" C:\bp\net.txt >> "%LOG%"
  taskkill /f /im opencode-cli.exe >nul 2>&1
  ping -n 3 127.0.0.1 >nul
  >> "%LOG%" echo -- ended
  tasklist > C:\bp\tasks.txt
  find /i "ping.exe" C:\bp\tasks.txt >> "%LOG%"
  netstat -ano > C:\bp\net.txt
  find ":28894" C:\bp\net.txt >> "%LOG%"
  start "" cmd /c "C:\bp\opencode-cli.exe run C:\bp\again.js > C:\bp\again.txt 2>&1"
  ping -n 9 127.0.0.1 >nul
  type C:\bp\again.txt >> "%LOG%"
  find "AGAIN free" C:\bp\again.txt >nul && (set /a OK+=1) || (set /a BAD+=1)
  taskkill /f /im ping.exe >nul 2>&1
  ping -n 3 127.0.0.1 >nul
)
(echo done)>COM1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
