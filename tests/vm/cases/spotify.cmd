@echo off
rem The real Spotify (its program folder, unpacked from its setup) with VistaExt: does it start, stay, and show
rem its sign-in page; and told an older Windows by hand, does the crash window offer Windows 10?
rem Files: VistaExtSetup.exe spotifyapp (a folder), VX_VM_NET=1 VX_VM_MEM=4096
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
set "D=%APPDATA%\Spotify"
xcopy /e /i /q /y "%S%\spotifyapp" "%D%" >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 "%D%" >> "%LOG%" 2>&1
start "" "%D%\Spotify.exe"
for /l %%n in (1,1,4) do (ping -n 21 127.0.0.1 >nul & (echo SHOT spotify%%n)>COM1)
call :running "Spotify runs after 80 seconds"
dir /b "%ProgramData%\VistaExt Diagnostics\errors" 2>nul | find /i "Spotify" >> "%LOG%" && (set /a BAD+=1 & >>"%LOG%" echo FAIL a report about Spotify) || (set /a OK+=1 & >>"%LOG%" echo ok   no report about Spotify)
tasklist /m *vx* /fi "imagename eq Spotify.exe" >> "%R%\modules.txt" 2>&1
tasklist /m mmdevapi.dll >> "%R%\modules.txt" 2>&1
xcopy /e /i /q /y "%LOCALAPPDATA%\Spotify" "%R%\spotify-data" >nul 2>&1
taskkill /f /im Spotify.exe >nul 2>&1
ping -n 5 127.0.0.1 >nul
reg add "HKCU\SOFTWARE\VistaExt\Layers" /v "%D%\Spotify.exe" /d WIN7 /f >nul 2>&1
start "" "%D%\Spotify.exe"
ping -n 25 127.0.0.1 >nul
(echo SHOT told7)>COM1
ping -n 5 127.0.0.1 >nul
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
copy "%LOCALAPPDATA%\VistaExt\crash-details.log" "%R%\" >nul 2>&1
findstr /s /c:"WIN7" "%R%\diag\report.txt" "%R%\diag\errors\*.txt" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   the report names this user's own setting) || (set /a BAD+=1 & >>"%LOG%" echo FAIL the report does not name this user's setting)
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
goto :eof
:running
tasklist /fi "imagename eq Spotify.exe" | find /i "Spotify.exe" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   %~1) || (set /a BAD+=1 & >>"%LOG%" echo FAIL %~1)
goto :eof
