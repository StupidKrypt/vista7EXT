@echo off
rem Microsoft's WebView2 setup, started by another setup (as the Epic Games Launcher's does), then a
rem WebView2 program with the runtime it installed; and Spotify's setup. Network needed:
rem   VX_VM_NET=1 VX_VM_MEM=4096 vmq.sh wv2setup tests/vm/cases/wv2setup.cmd <vm,...> VistaExtSetup.exe
rem     MicrosoftEdgeWebview2Setup.exe ParentSetup.exe SpotifySetup.exe [IE9 packages ie9-*.exe ie9-*.msu]
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "V=%S%\bin\x64\vmui.exe"
set /a OK=0, BAD=0
if not exist %SystemDrive%\vxie.txt > "%LOG%" ver
rem Internet Explorer 9 and its last update for Vista first (ie9-base.exe, ie9-kb4014661.msu; the script
rem runs again after each restart)
if exist "%S%\ie9-base.exe" (
    set "ST=0"
    if exist %SystemDrive%\vxie.txt set /p ST=<%SystemDrive%\vxie.txt
    if "!ST!"=="0" (
        >%SystemDrive%\vxie.txt echo 1
        start "" /wait "%S%\ie9-base.exe" /quiet /norestart /update-no
        >> "%LOG%" echo Internet Explorer 9: !errorlevel!
        shutdown /r /t 5 /f
        exit /b
    )
    if "!ST!"=="1" (
        >%SystemDrive%\vxie.txt echo 2
        copy /y "%S%\ie9-kb4014661.msu" %SystemDrive%\ie9u.msu >nul
        start "" /wait wusa.exe %SystemDrive%\ie9u.msu /quiet /norestart
        >> "%LOG%" echo its update: !errorlevel!
        shutdown /r /t 5 /f
        exit /b
    )
)
>> "%LOG%" reg query "HKLM\SOFTWARE\Microsoft\Internet Explorer" /v Version
"%V%" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
set "D=%USERPROFILE%\Downloads"
if not exist "%D%" md "%D%"
md "%TEMP%\eglv2-prereq-test" 2>nul
copy /y "%S%\MicrosoftEdgeWebview2Setup.exe" "%TEMP%\eglv2-prereq-test\" >nul
set "VXWV2=%TEMP%\eglv2-prereq-test\MicrosoftEdgeWebview2Setup.exe"
set "VXRES=%SystemDrive%\wv2res.txt"
call :wait 20
copy /y "%S%\ParentSetup.exe" "%D%\" >nul
call :wait 12
start "" "%D%\ParentSetup.exe"
for /l %%n in (1,1,40) do if not exist "%VXRES%" call :wait 10
(echo SHOT wv2)>COM1
type "%VXRES%" >> "%LOG%" 2>&1
findstr /c:"ended with 0 " "%VXRES%" >nul 2>&1 && (set /a OK+=1 & echo ok   WebView2's setup says it worked>> "%LOG%") || (set /a BAD+=1 & echo FAIL WebView2's setup>> "%LOG%")
set "W="
for /d %%d in ("%ProgramFiles(x86)%\Microsoft\EdgeWebView\Application\*") do if exist "%%d\msedgewebview2.exe" set "W=%%d"
if defined W (set /a OK+=1 & echo ok   the runtime is there: !W!>> "%LOG%") else (set /a BAD+=1 & echo FAIL no runtime>> "%LOG%")
if exist "%S%\SpotifySetup.exe" (
    copy /y "%S%\SpotifySetup.exe" "%D%\" >nul
    call :wait 12
    start "" "%D%\SpotifySetup.exe"
    for /l %%n in (1,1,5) do (call :wait 20 & (echo SHOT sp%%n)>COM1)
    "%V%" list > "%R%\windows-spotify.txt" 2>&1
    findstr /i /c:"Error code" "%R%\windows-spotify.txt" >> "%LOG%" && (set /a BAD+=1 & echo FAIL Spotify's setup shows an error>> "%LOG%")
    if not exist "%APPDATA%\Spotify\Spotify.exe" (
        taskkill /f /im SpotifySetup.exe >nul 2>&1
        set VX_TRACE=1
        "%S%\vxdbg-x64.exe" 40 "%D%\SpotifySetup.exe" > "%R%\debug-spotify.txt" 2>&1
        set VX_TRACE=
    )
    if exist "%APPDATA%\Spotify\Spotify.exe" (set /a OK+=1 & echo ok   Spotify is installed>> "%LOG%") else (set /a BAD+=1 & echo FAIL Spotify is not installed>> "%LOG%")
)
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\Microsoft\EdgeUpdate\Log" "%R%\edgelog\" /e /i /q /y >nul 2>&1
wevtutil qe Application /c:60 /rd:true /f:text > "%R%\events-app.txt" 2>nul
wevtutil qe System /c:40 /rd:true /f:text > "%R%\events-sys.txt" 2>nul
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
