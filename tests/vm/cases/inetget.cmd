@echo off
rem Large downloads through WinINet with VistaExt (tests/vm/inet/inetget.c), over HTTP from the host and
rem over HTTPS: do they all arrive? Network: VX_VM_NET=1; files VistaExtSetup.exe inetget.exe urls.txt
rem (urls.txt: <times>;<url> per line)
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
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
start "" /wait "%S%\VistaExtSetup.exe" /quiet
set "D=%SystemDrive%\inet"
md "%D%"
copy /y "%S%\inetget.exe" "%D%\" >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 "%D%\inetget.exe" >nul
for /f "usebackq tokens=1,2 delims=;" %%a in ("%S%\urls.txt") do (
    echo ### %%a times %%b>> "%LOG%"
    "%D%\inetget.exe" %%b %%a > "%D%\out.txt"
    if !errorlevel!==0 (set /a OK+=1) else set /a BAD+=1
    type "%D%\out.txt" >> "%LOG%"
)
echo RESULT: !OK! passed, !BAD! failed>> "%LOG%"
shutdown /s /t 3 /f
