@echo off
rem paint.net's own setup window program (SetupFrontEnd.exe, .NET, self-contained) with VistaExt: does it say
rem "SSE4.2 support is required", or go on? Files: VistaExtSetup.exe pdnapp (its unpacked x64 folder)
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
xcopy /e /i /q /y "%S%\pdnapp" C:\pdn >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 C:\pdn >> "%LOG%" 2>&1
start "" /d C:\pdn C:\pdn\SetupFrontEnd.exe
ping -n 26 127.0.0.1 >nul
(echo SHOT pdn)>COM1
ping -n 6 127.0.0.1 >nul
tasklist /v /fi "imagename eq SetupFrontEnd.exe" >> "%LOG%" 2>&1
rem its message box closed: only then is the report with its words written
taskkill /im SetupFrontEnd.exe >nul 2>&1
ping -n 8 127.0.0.1 >nul
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
findstr /s /c:"SSE4.2 support is required" "%R%\diag\*.txt" >nul && (set /a BAD+=1 & >>"%LOG%" echo FAIL it asks for SSE4.2) || (set /a OK+=1 & >>"%LOG%" echo ok   no word of SSE4.2)
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
