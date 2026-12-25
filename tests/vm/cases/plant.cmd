@echo off
rem A DLL with the name of one of VistaExt's, in a program's own folder, is not loaded (tests/vm/plant).
rem   tests/vm/plant/build.sh; vmq.sh plant tests/vm/cases/plant.cmd <vm,...> out/dist/VistaExtSetup.exe out/plant/x86 out/plant/x64
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
for %%a in (%ARCH%) do (
  call :one %%a none
  call :one %%a kernelvx
  call :one %%a uservx
)
>> "%LOG%" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:one
set "D=C:\pl_%1_%2"
md %D%
copy /y "%S%\%1\victim.exe" %D%\v%1%2.exe >nul
if not %2==none copy /y "%S%\%1\%2.dll" %D%\ >nul
"%ProgramFiles%\VistaExt\vxctl.exe" add %D%\v%1%2.exe >> "%LOG%" 2>&1
del C:\planted.txt 2>nul
%D%\v%1%2.exe > C:\o.txt 2>&1
set E=!errorlevel!
>> "%LOG%" echo ### %1 planted: %2, exit !E!
type C:\o.txt >> "%LOG%"
if exist C:\planted.txt (set /a BAD+=1& >> "%LOG%" echo FAIL %1 %2: the planted DLL ran) else (set /a OKN+=1& >> "%LOG%" echo ok   %1 %2: no planted DLL ran)
if !E!==0 (set /a OKN+=1& >> "%LOG%" echo ok   %1 %2: the program runs) else (set /a BAD+=1& >> "%LOG%" echo FAIL %1 %2: the program does not run)
if %2==kernelvx goto :eof
find /i "kernelvx.dll=C:\Windows\" C:\o.txt >nul && (set /a OKN+=1& >> "%LOG%" echo ok   %1 %2: VistaExt's kernelvx.dll is used) || (set /a BAD+=1& >> "%LOG%" echo FAIL %1 %2: VistaExt's kernelvx.dll is not used)
find "GetDpiForWindow=yes" C:\o.txt >nul && (set /a OKN+=1& >> "%LOG%" echo ok   %1 %2: its functions are there) || (set /a BAD+=1& >> "%LOG%" echo FAIL %1 %2: its functions are missing)
goto :eof
