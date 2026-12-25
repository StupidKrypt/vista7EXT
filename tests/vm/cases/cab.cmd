@echo off
rem The Compression API (tests/backport/t_cab.c) on real Windows. Windows 8.1's own functions take the
rem same test, and unpack what VistaExt packed (cd\cab-vx64.bin, cab-vx32.bin). On Vista and 7 VistaExt
rem packs these files again: they have to be the same bytes, so that 8.1's answer counts for them too.
rem   tests/backport/run.sh cab, tests/backport/cabimp.sh, then: vmq.sh cab tests/vm/cases/cab.cmd <vm,...> out/backport/cd
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "OS="
ver | find "6.0." >nul && set "OS=vista"
ver | find "6.1." >nul && set "OS=win7"
xcopy /e /q /y "%CDR%\vxvm\cd" C:\bp\ >nul
attrib -r C:\bp\*.* /s >nul
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
set /a OKN=0, BAD=0
for %%a in (%ARCH%) do (
    call :is 0 "%%a Windows' own" C:\bp\%%a\bptest.exe own cab sys
    if defined OS (
        call :is 0 "%%a VistaExt's" C:\bp\%%a\bptest.exe vx C:\bp\%%a\!OS! cab sys
        copy /y C:\bp\%%a\!OS!\*.dll C:\bp\%%a\imp\ >nul
        call :is 0 "%%a vxpatch /rewrite" C:\bp\%%a\imp\!OS!\vxpatch.exe /rewrite C:\bp\%%a\imp\cabimp.exe
        call :is 77 "%%a a program that imports them" C:\bp\%%a\imp\cabimp.exe
    )
)
if defined OS for %%n in (32 64) do if exist C:\bp\cab-vx%%n.bin call :is 0 "cab-vx%%n.bin: the same bytes" fc /b C:\bp\cab-vx%%n.bin "%CDR%\vxvm\cd\cab-vx%%n.bin"
>> "%R%\results.txt" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:is
set "WANT=%~1"
set "NAME=%~2"
>> "%R%\results.txt" echo ### !NAME!
%3 %4 %5 %6 %7 >> "%R%\results.txt" 2>&1
set "E=!errorlevel!"
if "!E!"=="!WANT!" (set /a OKN+=1& >> "%R%\results.txt" echo PASS) else (set /a BAD+=1& >> "%R%\results.txt" echo FAIL: exit !E!, not !WANT!)
goto :eof
