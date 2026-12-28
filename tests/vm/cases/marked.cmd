@echo off
rem Vista: "Open with VistaExt" on downloaded, signed programs (src/vxtray/marked.c). Vista itself refuses them without a word.
rem   vmq.sh marked tests/vm/cases/marked.cmd vista32,vista64 VistaExtSetup.exe vlc.exe bad.exe plain.exe
rem vlc.exe: a signed setup; bad.exe: the same with one byte changed; plain.exe: any program without a signature
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set "UI=%S%\bin\x86\vmui.exe"
set /a P=0, F=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
ping -n 10 127.0.0.1 >nul
set "T=%ProgramFiles%\VistaExt\vxtray.exe"
md C:\t
for %%m in (run start) do (
  call :put vlc
  start "" "%T%" /%%m C:\t\vlc.exe
  call :look %%m-vlc "VideoLAN" yes
  call :running vlc.exe no "%%m: nothing starts before the answer"
  "%UI%" key "class:#32770" 13 >nul
  ping -n 5 127.0.0.1 >nul
  call :running vlc.exe no "%%m: Enter means Cancel"
  if exist C:\t\vlc.exe (call :ok "%%m: the file is still there") else call :bad "%%m: the file is still there"
  start "" "%T%" /%%m C:\t\vlc.exe
  "%UI%" wait 60 "class:#32770" >nul
  ping -n 3 127.0.0.1 >nul
  "%UI%" key "class:#32770" 79 >nul
  ping -n 12 127.0.0.1 >nul
  (echo SHOT %%m-opened)>COM1
  ping -n 3 127.0.0.1 >nul
  call :running vlc.exe yes "%%m: Open starts it"
  taskkill /f /im vlc.exe >nul 2>&1
  ping -n 3 127.0.0.1 >nul
)
call :put bad
start "" "%T%" /start C:\t\bad.exe
call :look bad "VideoLAN" no
call :running bad.exe no "a changed file is not started"
taskkill /f /im vxtray.exe >nul 2>&1
call :put plain
start "" "%T%" /start C:\t\plain.exe
"%UI%" wait 60 "Security Warning" >nul
if errorlevel 1 (call :bad "unsigned: Windows asks as always") else call :ok "unsigned: Windows asks as always"
(echo SHOT plain)>COM1
ping -n 3 127.0.0.1 >nul
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: %P% passed, %F% failed
shutdown /s /t 3 /f
exit /b
:put
copy /y "%S%\%1.exe" C:\t\%1.exe >nul
(echo [ZoneTransfer]&echo ZoneId=3)> C:\t\%1.exe:Zone.Identifier
goto :eof
:look
rem <picture> <signer> <yes/no: VistaExt's question is expected>
"%UI%" wait 45 "class:#32770" >nul
ping -n 3 127.0.0.1 >nul
(echo SHOT %1)>COM1
ping -n 5 127.0.0.1 >nul
"%UI%" list > "%R%\%1.txt" 2>&1
findstr /c:"&Open" "%R%\%1.txt" >nul && (set "Q=yes") || set "Q=no"
if %Q%==%3 (call :ok "%1: VistaExt's question: %3") else call :bad "%1: VistaExt's question: %3"
goto :eof
:running
tasklist /fi "imagename eq %1" | find /i "%1" >nul && (set "Q=yes") || set "Q=no"
if %Q%==%2 (call :ok %3) else call :bad %3
goto :eof
:ok
set /a P+=1
>> "%LOG%" echo ok   %~1
goto :eof
:bad
set /a F+=1
>> "%LOG%" echo FAIL %~1
goto :eof
