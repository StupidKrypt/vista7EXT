@echo off
rem Both ends of a TLS connection in one program (tests/vm/tlslocal.c), as in the full suite: with VistaExt's own TLS.
rem 8.1 picks AES-CBC with SHA-384: blocks of the full 16384 bytes must go through with that too.
rem   vmq.sh tlslocal tests/vm/cases/tlslocal.cmd <vm,...> VistaExtSetup.exe <folder x86 with tlslocal.exe> <folder x64>
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
set /a OKN=0, BAD=0
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
for %%a in (%ARCH%) do (
  md C:\tl\%%a
  copy /y "%S%\%%a\tlslocal.exe" C:\tl\%%a\ >nul
  "%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 C:\tl\%%a\tlslocal.exe >> "%LOG%" 2>&1
  >> "%LOG%" echo ### %%a
  C:\tl\%%a\tlslocal.exe /secvx >> "%LOG%" 2>&1
  if "!errorlevel!"=="0" (set /a OKN+=1) else (set /a BAD+=1& >> "%LOG%" echo exit !errorlevel!)
)
>> "%LOG%" echo RESULT: %OKN% passed, %BAD% failed
shutdown /s /t 2 /f
