@echo off
rem Bun's own operations one by one (opencode.exe acts as Bun with BUN_BE_BUN=1). Files: VistaExtSetup.exe opbase opprobe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
xcopy /e /i /q /y "%S%\opbase" "%ProgramFiles%\opbase" >nul
xcopy /e /i /q /y "%S%\opprobe" "C:\opprobe" >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force "%ProgramFiles%\opbase" >nul 2>&1
set BUN_BE_BUN=1
start "" /b cmd /c ""%ProgramFiles%\opbase\opencode.exe" run C:\opprobe\p.js > %R%\probe.txt 2>&1"
ping -n 100 127.0.0.1 >nul
type %R%\probe.txt >> "%LOG%"
find "END" %R%\probe.txt >nul && (set /a OK=1, BAD=0) || (set /a OK=0, BAD=1)
find "FAIL" %R%\probe.txt >nul && set /a BAD+=1
xcopy /e /i /q /y "%ProgramData%\VistaExt Diagnostics" "%R%\diag" >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
