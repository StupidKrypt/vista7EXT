@echo off
rem Private data in the logs and reports: an older VistaExt writes some, then the new one is installed over it,
rem which cleans what is there (once) and writes none itself.
rem   vmq.sh private tests/vm/cases/private.cmd <vm,...> <folder old with a VistaExtSetup.exe up to 1.9.2 test 2> <folder new>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
set "A=x86"
if defined ProgramFiles(x86) set "A=x64"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "A=x64"
set "G=%ProgramData%\VistaExt Diagnostics"
set "U=%SystemDrive%\Users\zebedee"
set "SECRETS=zebedee zed.smith Hunter2xyz 76561198012345678"
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList\S-1-5-21-1-2-3-1234" /v ProfileImagePath /t REG_EXPAND_SZ /d "%U%" /f >nul
md "%U%\app" 2>nul
copy /y "%S%\bin\%A%\crashtest.exe" "%U%\app\" >nul
start "" /wait "%S%\old\VistaExtSetup.exe" /quiet
ping -n 10 127.0.0.1 >nul
call :crash
md "%G%\errors\seeded" 2>nul
> "%G%\errors\seeded\report.txt" echo KEEPTHIS 0xC0000005 in %U%\app\some.dll for zed.smith@example.com --password=Hunter2xyz steam 76561198012345678
call :count before
if !HITS! geq 2 (call :ok "older reports have private data in them: !HITS! files") else call :bad "the test's own older reports: !HITS! files"
start "" /wait "%S%\new\VistaExtSetup.exe" /quiet
ping -n 25 127.0.0.1 >nul
call :count after
if !HITS! equ 0 (call :ok "nothing private is left in them") else call :bad "private data left in !HITS! files"
find "KEEPTHIS 0xC0000005" "%G%\errors\seeded\report.txt" >nul && (call :ok "the rest of the report is still there") || call :bad "the report itself is gone"
dir /b /ad "%G%\errors" > "%R%\dirs1.txt"
call :crash
dir /b /ad "%G%\errors" > "%R%\dirs2.txt"
fc "%R%\dirs1.txt" "%R%\dirs2.txt" >nul && (call :bad "no new report was made") || call :ok "a new report was made"
call :count new
if !HITS! equ 0 (call :ok "nothing private in the new report") else call :bad "private data in !HITS! files with the new report"
xcopy "%G%" "%R%\vxdiag" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
>>"%LOG%" echo RESULT: %OKN% passed, %BAD% failed
shutdown /s /t 3 /f
goto :eof
:crash
"%ProgramFiles%\VistaExt\vxctl.exe" add "%U%\app" --ver REAL >nul 2>&1
start "" "%U%\app\crashtest.exe" --user zed.smith@example.com --password=Hunter2xyz
ping -n 25 127.0.0.1 >nul
taskkill /f /im crashtest.exe >nul 2>&1
ping -n 4 127.0.0.1 >nul
goto :eof
:count
set /a HITS=0
>> "%R%\hits.txt" echo ---- %1
for /f "delims=" %%f in ('findstr /s /i /m "%SECRETS%" "%G%\*.txt" "%G%\*.log" "%G%\*.reg" "%G%\*.wer" "%G%\*.csv" "%ProgramData%\VistaExt\*.log" 2^>nul') do (set /a HITS+=1& >> "%R%\hits.txt" echo %%f)
if "%1"=="before" goto :eof
findstr /s /i /n "%SECRETS%" "%G%\*.txt" "%G%\*.log" "%G%\*.reg" "%G%\*.wer" "%ProgramData%\VistaExt\*.log" >> "%R%\hits.txt" 2>nul
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
goto :eof
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
