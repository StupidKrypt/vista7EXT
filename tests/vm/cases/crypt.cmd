@echo off
rem Windows 8's size of CERT_CHAIN_ENGINE_CONFIG (cryvx) and Direct Manipulation (olevx) on the real Windows:
rem   tests/crypt/build.sh out/crypttest; vmq.sh crypt tests/vm/cases/crypt.cmd vista64,win7x64,win8x64 out/crypttest out/dist/VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set /a OK=0, BAD=0
ver > "%LOG%"
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
call :one x86
if exist "%SystemRoot%\SysWOW64" call :one x64
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 3 /f
exit /b 0
:one
set "P=%CDR%\vxvm\crypttest\%1"
for %%t in ("crypttest.exe cryvx.dll" "dmaniptest.exe olevx.dll") do for /f "tokens=1,2" %%a in (%%t) do (
    >> "%LOG%" echo ### %1 %%a, Windows' own
    "%P%\%%a" own >> "%LOG%" 2>&1
    set E=!errorlevel!
    ver | findstr /c:"6.0." /c:"6.1." >nul && (
        >> "%LOG%" echo ### %1 %%a, %%b
        "%P%\%%a" %%b >> "%LOG%" 2>&1
        set E=!errorlevel!
    )
    if !E!==0 (set /a OK+=1) else set /a BAD+=1
)
goto :eof
