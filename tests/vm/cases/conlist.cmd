@echo off
rem A program in a command window starts another one there and lists its handles (Go 1.21 and later): without VistaExt, with it.
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
set "B=x86"
if exist "%SystemRoot%\SysWOW64" set "B=x86 x64"
md C:\conl
for %%b in (%B%) do copy /y "%S%\bin\%%b\conlist.exe" "C:\conl\conlist-%%b.exe" >nul
for %%b in (%B%) do (start "" /wait "C:\conl\conlist-%%b.exe" "%R%\bare-%%b.txt")
start "" /wait "%S%\VistaExtSetup.exe" /quiet
for %%b in (%B%) do "%ProgramFiles%\VistaExt\vxctl.exe" add "C:\conl\conlist-%%b.exe" >> "%LOG%" 2>&1
for %%b in (%B%) do (
  start "" /wait "C:\conl\conlist-%%b.exe" "%R%\vx-%%b.txt"
  find "ok   all right" "%R%\vx-%%b.txt" >nul && (set /a OK+=1 & >>"%LOG%" echo ok   conlist %%b) || (set /a BAD+=1 & >>"%LOG%" echo FAIL conlist %%b)
)
for %%b in (%B%) do (>>"%LOG%" echo == bare %%b & type "%R%\bare-%%b.txt" >> "%LOG%" & >>"%LOG%" echo == VistaExt %%b & type "%R%\vx-%%b.txt" >> "%LOG%")
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
