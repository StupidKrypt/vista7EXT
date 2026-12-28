@echo off
rem "Get a Store app", as a person does it: the window, VLC from the live Store, the question, the download, its setup's first page.
rem   VX_VM_NET=1 vmq.sh store tests/vm/cases/store.cmd <vm,...> VistaExtSetup.exe
rem (which programs install and open: setups.cmd with "store:" and "winget:" in its list)
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "UI=%S%\bin\x86\vmui.exe"
set "VX=%ProgramFiles%\VistaExt"
set /a OK=0, BAD=0
> "%LOG%" ver
"%UI%" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
call :wait 20
ver | find "6.2." >nul && (echo KEYS meta_l-d>COM1)
call :wait 4
"%VX%\vxstore.exe" search vlc >> "%LOG%" 2>&1
call :check "the live Store answers" "if not errorlevel 1"
"%VX%\vxstore.exe" show store:XPDM1ZW6815MQM >> "%LOG%" 2>&1
start "" "%VX%\vxcenter.exe"
call :wait 6
(echo SHOT 1-main)>COM1
call :wait 3
"%UI%" close "class:VistaExtCenter" >nul 2>&1
call :wait 2
start "" "%VX%\vxcenter.exe" /store vlc
call :wait 25
(echo SHOT 2-found)>COM1
call :wait 3
rem (the Store's own VLC is 64-bit only: a 32-bit PC takes the second one, from Microsoft's list)
if not defined ProgramFiles(x86) (echo KEYS down)>COM1
call :wait 2
(echo KEYS ret)>COM1
call :wait 15
(echo SHOT 3-question)>COM1
"%UI%" list > "%R%\question.txt" 2>&1
find /i "Download and install" "%R%\question.txt" >nul && (set /a OK+=1 & >> "%LOG%" echo ok   the question) || (set /a BAD+=1 & >> "%LOG%" echo FAIL the question)
start "" /b cmd /c ""%UI%" watch 260 > "%R%\watch.txt" 2>&1"
call :wait 3
(echo KEYS ret)>COM1
for /l %%n in (1,1,40) do if not exist "%USERPROFILE%\Downloads\vlc-*.exe" call :wait 4
if exist "%USERPROFILE%\Downloads\vlc-*.exe" (set /a OK+=1 & >> "%LOG%" echo ok   downloaded) else (set /a BAD+=1 & >> "%LOG%" echo FAIL not downloaded)
dir "%USERPROFILE%\Downloads" >> "%LOG%"
rem up to two minutes for Windows' question about a file from the internet (Vista reads all of it first), or the setup itself
set "SEEN="
for /l %%n in (1,1,40) do if not defined SEEN (
  call :wait 4
  "%UI%" list > "%R%\opened.txt" 2>&1
  find /i "Security Warning" "%R%\opened.txt" >nul && set "SEEN=question"
  rem (Vista: VistaExt's own question, src/vxtray/marked.c)
  findstr /c:"[Button] &Open" "%R%\opened.txt" >nul && set "SEEN=vistaext"
  find /i "Installer Language" "%R%\opened.txt" >nul && set "SEEN=setup"
  find /i "VLC media player" "%R%\opened.txt" >nul && set "SEEN=setup"
)
>> "%LOG%" echo seen: !SEEN! !TIME!
tasklist > "%R%\tasks.txt"
(echo SHOT 4-opened)>COM1
call :wait 4
if "!SEEN!"=="question" ((echo KEYS alt-r)>COM1)
if "!SEEN!"=="vistaext" ((echo KEYS alt-o)>COM1)
call :wait 25
(echo SHOT 5-setup)>COM1
call :wait 3
"%UI%" list > "%R%\setup.txt" 2>&1
"%UI%" front > "%R%\front.txt" 2>&1
type "%R%\front.txt" >> "%LOG%"
findstr /i "Installer VLC" "%R%\front.txt" | find /v "VistaExt" >nul && (set /a OK+=1 & >> "%LOG%" echo ok   the setup is in front) || (set /a BAD+=1 & >> "%LOG%" echo FAIL the setup is in front)
tasklist | findstr /i "vlc" >nul && (set /a OK+=1 & >> "%LOG%" echo ok   VLC's setup runs) || (set /a BAD+=1 & >> "%LOG%" echo FAIL VLC's setup does not run)
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:check
%~2 (set /a OK+=1 & >> "%LOG%" echo ok   %~1) else (set /a BAD+=1 & >> "%LOG%" echo FAIL %~1)
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
