@echo off
rem WebSockets over WinHTTP: tests/vm/ws/wstest.exe against tests/vm/ws/server.py on the PC that runs the
rem VMs (10.0.2.2 from inside; the server listens on its 127.0.0.1). Vista and 7: VistaExt's winhtvx.dll over
rem Windows' own winhttp.dll, with VistaExt installed (Vista gets its TLS from there). 8 and 8.1: Windows' own.
rem   VX_VM_NET=1 vmq.sh ws tests/vm/cases/ws.cmd <vm,...> <folder ws> <VistaExtSetup.exe>
rem   (folder ws: ca.cer, x86\wstest.exe, x64\wstest.exe, x86\vista\winhtvx.dll, x86\win7\..., x64\...)
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "S=%CDR%\vxvm"
set "OS="
ver | find "6.0." >nul && set "OS=vista"
ver | find "6.1." >nul && set "OS=win7"
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
set /a OKN=0, BAD=0
if defined OS start "" /wait "%S%\VistaExtSetup.exe" /quiet
for %%a in (%ARCH%) do call :one %%a
copy /y "%ProgramData%\VistaExt\VistaExt.log" "%R%\" >nul 2>&1
>> "%R%\results.txt" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:one
set "D=%ProgramFiles%\VXT-ws-%1"
mkdir "%D%"
copy /y "%S%\ws\%1\wstest.exe" "%D%\" >nul
set "W=own"
rem (registered, as a real program is: Vista and 7 get their modern TLS from VistaExt)
if defined OS "%ProgramFiles%\VistaExt\vxctl.exe" add "%D%\wstest.exe" >> "%R%\results.txt" 2>&1
set "W="
if exist "%SystemRoot%\System32\winhtvx.dll" set "W=%SystemRoot%\System32\winhtvx.dll"
if %1==x86 if exist "%SystemRoot%\SysWOW64\winhtvx.dll" set "W=%SystemRoot%\SysWOW64\winhtvx.dll"
if not defined OS set "W=own"
if not defined W >> "%R%\results.txt" echo no installed winhtvx.dll
rem (time for VistaExt to see the new program)
ping -n 40 127.0.0.1 >nul
>> "%R%\results.txt" echo ### %1 %W%
if not defined HOSTSDONE "%D%\wstest.exe" hosts 10.0.2.2 "%S%\ws\ca.cer" >> "%R%\results.txt" 2>&1
set HOSTSDONE=1
"%D%\wstest.exe" ca "%S%\ws\ca.cer" >> "%R%\results.txt" 2>&1
"%D%\wstest.exe" "%W%" vx.test 8460 >> "%R%\results.txt" 2>&1
if "!errorlevel!"=="0" (set /a OKN+=1) else (set /a BAD+=1& >> "%R%\results.txt" echo exit !errorlevel!)
goto :eof
