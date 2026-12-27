@echo off
rem Programs that use Windows' own encryption and servers that accept only modern ciphers (tests/vm/tls: server.py on the
rem host, modtls.c here). Each way first as Windows does it, then with VistaExt.
rem   tests/vm/tls/build.sh; python3 -I tests/vm/tls/server.py out/tls/cert &
rem   VX_VM_NET=1 vmq.sh modtls tests/vm/cases/modtls.cmd <vm,...> out/dist/VistaExtSetup.exe out/tls/x86 out/tls/x64
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OKN=0, BAD=0
rem (on an empty line of its own; "Windows' own" fails with it if the name is not found: seen once on Vista)
for /l %%i in (1,1,10) do ping -n 1 vx.test >nul 2>&1 || (
  >> %windir%\System32\drivers\etc\hosts echo.
  >> %windir%\System32\drivers\etc\hosts echo 10.0.2.2 vx.test
  ipconfig /flushdns >nul 2>&1
  ping -n 3 127.0.0.1 >nul
)
ping -n 1 vx.test >> "%LOG%" 2>&1 || call :bad "the test is worth nothing: the server's name is not found"
certutil -addstore Root "%S%\x86\ca.cer" >> "%LOG%" 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
ping -n 12 127.0.0.1 >nul
set "ARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "ARCH=x86 x64"
for %%a in (%ARCH%) do (
  md C:\%%a\own C:\%%a\with
  copy /y "%S%\%%a\*.*" C:\%%a\own >nul
  copy /y "%S%\%%a\*.*" C:\%%a\with >nul
  "%ProgramFiles%\VistaExt\vxctl.exe" add C:\%%a\with\modtls.exe >> "%LOG%" 2>&1
  for %%t in (winhttp winhttp-big winhttp-post winhttp-older winhttp-cert winhttp-cert-optional wininet wininet-big wininet-post wininet-older wininet-cert sspi-12 sspi-none sspi-nodata sspi-alpn sspi-issuers sspi-cert sspi-asked sspi-asked-older sspi-supplied sspi-supplied-older winhttp-optional-older) do (
    C:\%%a\own\modtls.exe %%t > C:\o.txt 2>&1
    >> "%LOG%" echo info %%a %%t, Windows' own: !errorlevel!
    type C:\o.txt >> "%LOG%"
    C:\%%a\with\modtls.exe %%t > C:\o.txt 2>&1
    if !errorlevel!==0 (call :ok "%%a %%t") else call :bad "%%a %%t (!errorlevel!)"
    type C:\o.txt >> "%LOG%"
  )
  rem (told of it only after the server's refusal, one program in five saw nothing but a broken connection)
  set /a N=0
  for /l %%n in (1,1,40) do (
    C:\%%a\with\modtls.exe winhttp-cert > C:\o.txt 2>&1
    if !errorlevel!==0 set /a N+=1
  )
  if !N!==40 (call :ok "%%a winhttp-cert, 40 times") else call :bad "%%a winhttp-cert: right only !N! of 40 times"
)
>> "%LOG%" echo RESULT: !OKN! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
exit /b 0
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
exit /b 0
