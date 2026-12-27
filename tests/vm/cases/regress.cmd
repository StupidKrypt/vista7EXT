@echo off
rem Real Brave and Spotify with VistaExt, their web processes in the sandbox, started without full rights as
rem most people do. Counts processes that ended with an error in programs.log.
rem (Steam: steam-user.cmd. limited.exe ends what it started after 60 seconds, in the middle of Steam's update.)
rem   VX_VM_NET=1 VX_VM_MEM=6144 VX_VM_SMP=8 vmq.sh regress tests/vm/cases/regress.cmd <vm,...> VistaExtSetup.exe [BraveBrowserStandaloneSetup.exe] [SpotifySetup.exe]
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "PF=%ProgramFiles(x86)%"
if "%PF%"=="" set "PF=%ProgramFiles%"
set "LIM=%S%\bin\x64\limited.exe"
set /a OK=0, BAD=0
> "%LOG%" ver
"%S%\bin\x64\vmui.exe" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
call :wait 30
if not exist "%USERPROFILE%\Downloads" md "%USERPROFILE%\Downloads"
for %%f in (BraveBrowserStandaloneSetup SpotifySetup) do if exist "%S%\%%f.exe" copy /y "%S%\%%f.exe" "%USERPROFILE%\Downloads\" >nul
call :wait 12
if not exist "%S%\BraveBrowserStandaloneSetup.exe" goto spotify
start "" /wait "%USERPROFILE%\Downloads\BraveBrowserStandaloneSetup.exe" /silent /install
call :wait 25
taskkill /f /im brave.exe >nul 2>&1
call :wait 5
set "B=%ProgramFiles%\BraveSoftware\Brave-Browser\Application\brave.exe"
for /l %%n in (1,1,5) do (
  start "" "%LIM%" "%B%" --no-first-run https://example.com/
  call :wait 25
  (echo SHOT brave%%n)>COM1
  "%S%\bin\x64\vmui.exe" list > "%R%\windows-brave%%n.txt" 2>&1
  call :window windows-brave%%n.txt "Example Domain" "Brave: start %%n shows the page"
  rem (the picture is taken a few seconds after it is asked for)
  call :wait 6
  taskkill /f /im brave.exe >nul 2>&1
  call :wait 4
)
call :count brave.exe "Brave: no process crashed"
:spotify
if not exist "%S%\SpotifySetup.exe" goto end
rem (it refuses to be installed by an administrator with full rights)
start "" "%LIM%" "%USERPROFILE%\Downloads\SpotifySetup.exe"
for /l %%n in (1,1,8) do (call :wait 21 & (echo SHOT spotify%%n)>COM1)
call :count Spotify.exe "Spotify: no process crashed"
"%S%\bin\x64\vmui.exe" list > "%R%\windows-spotify.txt" 2>&1
call :window windows-spotify.txt "Chrome_RenderWidgetHostHWND" "Spotify: its window with a page is there"
:end
tasklist > "%R%\tasks.txt"
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%LOCALAPPDATA%\VistaExt" "%R%\vxuser\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
rem (ended by taskkill: 1)
:count
set "P=%ProgramData%\VistaExt Diagnostics\programs.log"
set A=0& set F=0
for /f %%c in ('find /i "%~1" ^< "%P%" ^| find "started" /c') do set A=%%c
for /f %%c in ('find /i "%~1" ^< "%P%" ^| find "FAILED" ^| find "(0xC0000005)" /c') do set /a F+=%%c
for /f %%c in ('find /i "%~1" ^< "%P%" ^| find "FAILED" ^| find "(0x80000003)" /c') do set /a F+=%%c
>> "%LOG%" echo %~1: !A! started, !F! crashed
if !A! gtr 0 if !F!==0 (set /a OK+=1 & >> "%LOG%" echo ok   %~2 & goto :eof)
set /a BAD+=1
>> "%LOG%" echo FAIL %~2
goto :eof
rem no crash is not enough: the window must be there
:window
find /i "%~2" "%R%\%~1" >nul
if errorlevel 1 (set /a BAD+=1 & >> "%LOG%" echo FAIL %~3) else (set /a OK+=1 & >> "%LOG%" echo ok   %~3)
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
