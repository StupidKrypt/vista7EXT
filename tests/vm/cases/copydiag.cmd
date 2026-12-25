@echo off
rem "Copy diagnostics automatically" (vxtray/copydiag.c), through the icon's menu, with USB sticks that are
rem plugged in and pulled out. Files: VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
set "TRAY=%ProgramFiles%\VistaExt\vxtray.exe"
set "DG=%ProgramData%\VistaExt Diagnostics"
set /a OK=0, BAD=0
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
call :rep one
echo USB IN a> COM1
call :zz 45
call :menu
echo SHOT menu> COM1
call :zz 4
echo KEYS c> COM1
call :zz 5
echo SHOT submenu> COM1
call :zz 4
echo KEYS t> COM1
call :zz 6
echo SHOT ask> COM1
call :zz 4
echo KEYS alt-c> COM1
call :zz 12
reg query HKCU\SOFTWARE\VistaExt\Tray >> "%LOG%" 2>&1
reg export HKCU\SOFTWARE\VistaExt\Tray C:\drive.reg >nul
call :find A
call :is one "choosing the drive copies what is there"
call :rep two
call :zz 48
call :is two "a new report is copied by itself"
echo USB OUT a> COM1
call :zz 8
call :rep three
call :zz 40
echo USB IN b> COM1
call :zz 40
call :find B
if defined D (call :pass "the other stick is there") else call :fail "the other stick is there"
if defined D if exist "!D!\VistaExt Diagnostics" (call :fail "another stick gets nothing") else call :pass "another stick gets nothing"
echo USB IN a> COM1
call :zz 30
call :find A
call :is three "a report made while the drive was out is copied when it comes back"
call :menu
echo KEYS c> COM1
call :zz 5
echo SHOT submenu2> COM1
call :zz 4
echo KEYS f> COM1
call :zz 8
echo SHOT folder> COM1
call :zz 4
md "C:\my copies"
echo KEYS alt-f ctrl-a> COM1
call :zz 4
echo TYPE c:/my copies> COM1
call :zz 6
echo SHOT folder2> COM1
call :zz 4
echo KEYS ret> COM1
call :zz 6
echo SHOT notfound> COM1
call :zz 4
rem (the message, then the path again: rightly written)
echo KEYS ret alt-f ctrl-a> COM1
call :zz 5
echo TYPE c:\my copies> COM1
call :zz 6
echo KEYS ret> COM1
call :zz 6
echo SHOT ask2> COM1
call :zz 4
echo KEYS alt-c> COM1
call :zz 10
reg query HKCU\SOFTWARE\VistaExt\Tray >> "%LOG%" 2>&1
set "D=C:\my copies"
call :is one "a chosen folder gets what is there"
call :rep four
call :zz 48
call :is four "and what is new"
call :find A
call :isnt four "the drive chosen before gets nothing more"
call :menu
echo KEYS c> COM1
call :zz 5
echo KEYS o> COM1
call :zz 5
call :rep five
call :zz 45
set "D=C:\my copies"
call :isnt five "off: nothing is copied"
rem as an ordinary user, who cannot write to the diagnostics folder
taskkill /f /im vxtray.exe >nul 2>&1
reg add HKCU\SOFTWARE\VistaExt\Tray /v CopyMode /t REG_DWORD /d 2 /f >nul
runas /trustlevel:0x20000 "\"%TRAY%\"" >> "%LOG%" 2>&1
call :zz 20
call :is five "without administrator rights"
taskkill /f /im vxtray.exe >nul 2>&1
reg import C:\drive.reg >nul 2>&1
runas /trustlevel:0x20000 "\"%TRAY%\"" >> "%LOG%" 2>&1
call :zz 20
call :find A
call :is five "to the drive, without administrator rights"
dir /s /b "C:\my copies" >> "%LOG%" 2>&1
tasklist | findstr /i vxtray >> "%LOG%"
>> "%LOG%" echo RESULT: %OK% passed, %BAD% failed
shutdown /s /t 3 /f
exit /b

:rep
md "%DG%\errors\%1" 2>nul
> "%DG%\errors\%1\report.txt" echo report %1
exit /b
:zz
ping -n %1 127.0.0.1 >nul
exit /b
:menu
taskkill /f /im vxtray.exe >nul 2>&1
start "" "%TRAY%" /showmenu
call :zz 6
exit /b
:find
set "D="
for %%i in (D E F G H I J K L M N O P) do vol %%i: 2>nul | findstr /i "VXSTICK%1" >nul && set "D=%%i:"
>> "%LOG%" echo stick %1: %D%
exit /b
:is
fc "%DG%\errors\%1\report.txt" "%D%\VistaExt Diagnostics\%COMPUTERNAME%\errors\%1\report.txt" >nul 2>&1 && (call :pass %2) || call :fail %2
exit /b
:isnt
if exist "%D%\VistaExt Diagnostics\%COMPUTERNAME%\errors\%1" (call :fail %2) else call :pass %2
exit /b
:pass
set /a OK+=1
>> "%LOG%" echo ok   %~1
exit /b
:fail
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
exit /b
