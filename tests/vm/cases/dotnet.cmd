@echo off
rem Exceptions in .NET 8, 9 and 10 programs that bring their runtime (tests/vm/dotnet), run by VistaExt.
rem   vmq.sh dotnet tests/vm/cases/dotnet.cmd <64-bit vm,...> VistaExtSetup.exe out/dntest/x64
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 10 127.0.0.1 >nul
xcopy "%S%\x64" C:\dntest /e /i /q /y >nul
"%ProgramFiles%\VistaExt\vxctl.exe" add C:\dntest > "%R%\add.txt" 2>&1
ping -n 5 127.0.0.1 >nul
for %%v in (net8.0 net9.0 net10.0 single9) do for %%t in (throw again nested null divide cctor native nodll reflect filter thread taskbar unhandled) do (
  "%S%\bin\x64\nofault.exe" 20 C:\dntest\%%v\dntest.exe %%t > "%R%\out.txt" 2>&1
  set "E=!errorlevel!"
  find "ok %%t" "%R%\out.txt" >nul && (set /a OKN+=1& >>"%LOG%" echo ok    %%v %%t) || (set /a BAD+=1& >>"%LOG%" echo FAIL  %%v %%t: !E!& type "%R%\out.txt" >> "%R%\failed.txt")
)
wevtutil qe Application /c:30 /rd:true /f:text > "%R%\events.txt" 2>&1
>>"%LOG%" echo RESULT: %OKN% passed, %BAD% failed
shutdown /s /t 3 /f
