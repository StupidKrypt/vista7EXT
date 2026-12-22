@echo off
rem Windows' rich edit control with the Rockstar installer's terms (richtest.c),
rem without VistaExt. tests/vm/vm.sh run <vm> tests/vm/cases/richtest.cmd
rem   <folder with x64\richtest.exe, x86\richtest.exe> <folder "eula" with the .rtf files>
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "OSA=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "OSA=x64"
ver > "%R%\results.txt"
for /f "tokens=2 delims==" %%a in ('wmic datafile where "name='%SystemDrive%\\Windows\\System32\\msftedit.dll'" get version /format:list 2^>nul ^| find "="') do >> "%R%\results.txt" echo msftedit.dll %%a
set "F="
for %%f in ("%CDR%\vxvm\eula\*.rtf") do set "F=!F! "%%f""
"%CDR%\vxvm\vmui\%OSA%\richtest.exe" !F! >> "%R%\results.txt" 2>&1
set "BAD=!errorlevel!"
rem with VistaExtSetup.exe on the CD: the same again, run by VistaExt
if exist "%CDR%\vxvm\VistaExtSetup.exe" (
    start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
    mkdir C:\rich
    copy /y "%CDR%\vxvm\vmui\%OSA%\richtest.exe" C:\rich\ >nul
    "%ProgramFiles%\VistaExt\vxpatch.exe" /force C:\rich\richtest.exe >> "%R%\patch.txt" 2>&1
    >> "%R%\results.txt" echo ### with VistaExt
    C:\rich\richtest.exe !F! >> "%R%\results.txt" 2>&1
    set "BAD=!errorlevel!"
)
if "!BAD!"=="0" (>> "%R%\results.txt" echo RESULT: 1 passed, 0 failed) else >> "%R%\results.txt" echo RESULT: 0 passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
