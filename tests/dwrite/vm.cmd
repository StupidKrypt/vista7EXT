@echo off
rem vm.cmd - tests/dwrite in a real Windows (tests/vm/vm.sh run <vm> tests/dwrite/vm.cmd <folder dw>).
rem dw\<vista|win7|win8>-<x64|x86>\ hold dwdump.exe and dwrvx.dll, dw\fonts\ the fonts (as run.sh
rem copies them). Compare the vx-<arch>.txt it leaves with run.sh's win10-x64\native.txt:
rem compare.py. The programs start from here, not from the CD: Windows 8 closes files on it.
setlocal enabledelayedexpansion
set CD=%1
for %%d in (D E F G H I J K) do if exist %%d:\vxresults.marker set RES=%%d:
set OS=win8
ver | find "6.0." >nul && set OS=vista
ver | find "6.1." >nul && set OS=win7
xcopy /e /i /q /y %CD%\vxvm\dw C:\dw >nul
set P=0
set F=0
set A=x86
if exist %SystemRoot%\SysWOW64\kernel32.dll set A=x86 x64
ver > %RES%\results.txt
for %%a in (%A%) do (
    copy /y %SystemRoot%\System32\dwrite.dll %RES%\dwrite-native.dll >nul 2>&1
    pushd C:\dw\%OS%-%%a
    dwdump.exe vx ..\fonts vx-%%a.txt
    set E=!errorlevel!
    copy /y vx-%%a.txt %RES%\ >nul
    find "END good" vx-%%a.txt >nul && (set /a P+=1) || (set /a F+=1)
    find "BAD " vx-%%a.txt >nul && (set /a F+=1) || (set /a P+=1)
    echo %%a: exit code !E! >> %RES%\results.txt
    findstr /b "BAD INFO END" vx-%%a.txt >> %RES%\results.txt
    popd
)
echo RESULT: %P% passed, %F% failed>> %RES%\results.txt
shutdown /s /t 0 /f
