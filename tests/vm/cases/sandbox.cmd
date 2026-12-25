@echo off
rem Sandboxed children with VistaExt (LOAD-3): tests/sandbox/sandboxtest.c, and
rem Chromium itself with its sandbox on, if it is on the CD.
rem   tests/sandbox/run.sh build
rem   tests/vm/case.sh sandbox win8x64,win8x86,win81x64,win81x86 out/dist/VistaExtSetup.exe \
rem       out/test/sandbox/vm [<folder named chrome with chrome.exe in it>]
rem and tests/sbox/sbox.c (Chromium's sandbox call by call; folder out/test/sbox/sbox).
rem Before the fix each kind but "none" fails on 8 and 8.1 with error 127 (a function is
rem missing); Vista and 7 pass before and after (their loader tells about a DLL in time).
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "VX=%ProgramFiles%\VistaExt"
set /a OK=0, BAD=0
set "OSA=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "OSA=x64"
> "%LOG%" echo sandboxed children
ver >> "%LOG%"
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
call :say "VistaExtSetup.exe /quiet: exit code !errorlevel!"
if not exist "%VX%\vxpatch.exe" (
    set /a BAD+=1
    call :say "FAIL: VistaExt did not install"
    goto :end
)
ping -n 11 127.0.0.1 >nul
for %%a in (x64 x86) do call :arch %%a
if exist "%CDR%\vxvm\chrome\chrome.exe" call :chrome
goto :end

:arch
if "%1"=="x64" if /i not "%PROCESSOR_ARCHITECTURE%"=="AMD64" goto :eof
xcopy "%CDR%\vxvm\vm\%1" "C:\sandboxtest\%1\" /e /i /q /y >nul
attrib -r "C:\sandboxtest\%1\*"
"%VX%\vxpatch.exe" /q /force /winver:WIN10 "C:\sandboxtest\%1\sandboxtest.exe" >> "%LOG%" 2>&1
pushd "C:\sandboxtest\%1"
set "KINDS=none chromium firefox-over-chromium firefox"
if "%1"=="x64" set "KINDS=!KINDS! chromium-old firefox-short near"
for %%k in (!KINDS!) do (
    call :say "### %1: %%k"
    sandboxtest.exe %%k >> "%LOG%" 2>&1
    call :result !errorlevel! "%1: %%k"
)
popd
if not exist "%CDR%\vxvm\sbox\%1\sbox.exe" goto :eof
xcopy "%CDR%\vxvm\sbox\%1" "C:\sboxtest\%1\" /e /i /q /y >nul
attrib -r "C:\sboxtest\%1\*"
"%VX%\vxpatch.exe" /q /force /winver:WIN10 "C:\sboxtest\%1\sbox.exe" >> "%LOG%" 2>&1
call :say "### %1: Chromium's sandbox, call by call"
"C:\sboxtest\%1\sbox.exe" >> "%LOG%" 2>&1
call :result !errorlevel! "%1: sbox"
rem the same as somebody without full rights, as most people start a browser
"%CDR%\vxvm\bin\%OSA%\limited.exe" "C:\sboxtest\%1\sbox.exe" >> "%LOG%" 2>&1
call :result !errorlevel! "%1: sbox without full rights"
goto :eof

:chrome
rem The text 42 is made by the page's script, so by a renderer, a sandboxed child.
rem No --no-sandbox: the program is set up by hand, with a version and nothing else.
call :say "### Chromium with its sandbox"
xcopy "%CDR%\vxvm\chrome" "C:\sbchrome\" /e /i /q /y >nul
attrib -r "C:\sbchrome\*" /s /d
"%VX%\vxpatch.exe" /q /force /winver:WIN10 "C:\sbchrome\chrome.exe" >> "%LOG%" 2>&1
rem (the service must not have put its own switches there)
reg query "HKLM\SOFTWARE\VistaExt\Layers" >> "%LOG%" 2>&1
reg query "HKLM\SOFTWARE\VistaExt\Layers" 2>nul | find /i "sbchrome" | find /i "no-sandbox" >nul
if not errorlevel 1 (
    call :result 1 "Chromium's sandbox is not switched off by a setting"
    goto :eof
)
> "C:\sbchrome\t.htm" echo ^<p id=x^>^</p^>^<script^>x.textContent='sum='+6*7^</script^>
start "" /b cmd /c ""C:\sbchrome\chrome.exe" --headless --disable-gpu --user-data-dir=C:\sbprofile --enable-logging=stderr --v=1 --dump-dom file:///C:/sbchrome/t.htm > "%R%\chrome-out.txt" 2> "%R%\chrome-err.txt""
ping -n 61 127.0.0.1 >nul
wmic process where "name='chrome.exe'" get processid,commandline /format:list 2>nul | find "=" > "%R%\chrome-processes.txt"
taskkill /f /im chrome.exe >nul 2>&1
find "sum=42" "%R%\chrome-out.txt" >nul 2>&1
call :result !errorlevel! "Chromium: a sandboxed renderer ran the page's script"
goto :eof

:result
if "%~1"=="0" (
    set /a OK+=1
    call :say "PASS: %~2"
) else (
    set /a BAD+=1
    call :say "FAIL: %~2 [%~1]"
)
goto :eof

:end
wevtutil qe Application /c:60 /rd:true /f:text > "%R%\events-app.txt" 2>nul
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
call :say "RESULT: !OK! passed, !BAD! failed"
(echo done)>COM1
shutdown /s /t 5 /f
exit /b 0

:say
echo %~1
>> "%LOG%" echo %~1
2>nul >COM1 echo %~1
goto :eof
