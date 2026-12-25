@echo off
rem Setup when an antivirus program removes a file while it installs, and its warning when Windows Defender is on: pictures.
rem   vmq.sh setupav tests/vm/cases/setupav.cmd <vm,...> VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
set "A=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "A=x64"
set "U=%S%\bin\%A%\vmui.exe"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "SL=%ProgramData%\VistaExt\setup.log"
> "%LOG%" ver
set /a OKN=0, BAD=0
sc query WinDefend >> "%LOG%" 2>&1
reg query "HKLM\SOFTWARE\Microsoft\Windows Defender\Real-Time Protection" >> "%LOG%" 2>&1
reg query "HKLM\SOFTWARE\Microsoft\Windows Defender" /v DisableAntiSpyware >> "%LOG%" 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
call :code 0 "a whole installation" !errorlevel!
copy /y "%SL%" "%R%\log-whole.txt" >nul
findstr /b /c:"Checked: all" "%SL%" >nul && (call :ok "it was checked") || call :bad "it was not checked"
findstr /c:"service is not running" "%SL%" >nul && call :bad "the service does not run"
rem taken after it was copied
> "%TEMP%\av.cmd" echo @echo off
>>"%TEMP%\av.cmd" echo :w
>>"%TEMP%\av.cmd" echo findstr /c:"file(s) added" "%SL%" ^>nul 2^>^&1 ^|^| goto w
>>"%TEMP%\av.cmd" echo del /f /q "%windir%\System32\dnsvx.dll"
del /q "%SL%"
start "" /min cmd /c "%TEMP%\av.cmd"
start "" /wait "%S%\VistaExtSetup.exe" /quiet
call :code 2 "a file taken after it was copied" !errorlevel!
copy /y "%SL%" "%R%\log-taken.txt" >nul
findstr /b /c:"Missing or blocked: " "%SL%" | findstr /i /c:"dnsvx.dll" >nul && (call :ok "it is named") || call :bad "it is not named"
rem taken from the unpacked ones, with the windows
set "B=win8"
ver | findstr /c:" 6.0." >nul && set "B=vista"
ver | findstr /c:" 6.1." >nul && set "B=win7"
> "%TEMP%\av2.cmd" echo @echo off
>>"%TEMP%\av2.cmd" echo :w
>>"%TEMP%\av2.cmd" echo for /d %%%%d in ("%windir%\Temp\VistaExtSetup.*") do if exist "%%%%d\!B!\%A%\olevx.dll" del /f /q "%%%%d\!B!\%A%\olevx.dll" ^& if not exist "%%%%d\!B!\%A%\olevx.dll" exit
>>"%TEMP%\av2.cmd" echo goto w
rem (a stand-in, where this Windows' Defender does not run: the warning)
sc query WinDefend | find "RUNNING" >nul || (
  sc config WinDefend start= demand & sc start WinDefend
  ping -n 6 127.0.0.1
) >nul 2>&1
sc query WinDefend | find "STATE" >> "%LOG%"
start "" /min cmd /c "%TEMP%\av2.cmd"
rem (Windows 8: from the Start screen to the desktop)
if "!B!"=="win8" explorer.exe shell:::{3080F90D-D7AD-11D9-BD98-0000947B0257}
ping -n 4 127.0.0.1 >nul
start "" "%S%\VistaExtSetup.exe" /norestorepoint
ping -n 8 127.0.0.1 >nul
(echo SHOT start)>COM1
"%U%" list > "%R%\windows.txt" 2>&1
"%U%" click "VistaExt Setup" 250 20 >> "%LOG%" 2>&1
ping -n 2 127.0.0.1 >nul
"%U%" key "VistaExt Setup" 13 >> "%LOG%" 2>&1
ping -n 5 127.0.0.1 >nul
(echo SHOT warning)>COM1
ping -n 6 127.0.0.1 >nul
"%U%" list >> "%R%\windows.txt" 2>&1
"%U%" key "VistaExt" 67 >> "%LOG%" 2>&1
ping -n 40 127.0.0.1 >nul
(echo SHOT result)>COM1
ping -n 6 127.0.0.1 >nul
"%U%" list >> "%R%\windows.txt" 2>&1
copy /y "%SL%" "%R%\log-unpacked.txt" >nul
findstr /b /c:"Missing or blocked: " "%SL%" | findstr /i /c:"olevx.dll" >nul && (call :ok "a file taken from the unpacked ones is named") || call :bad "a file taken from the unpacked ones is not named"
if exist "%windir%\System32\olevx.dll" (call :ok "the earlier version's is still there") else call :bad "the earlier version's is gone"
>> "%LOG%" echo RESULT: %OKN% passed, %BAD% failed
shutdown /s /t 5 /f
goto :eof
:code
if "%~1"=="%~3" (call :ok "%~2: %~3") else call :bad "%~2: %~3, not %~1"
goto :eof
:ok
set /a OKN+=1
>> "%LOG%" echo ok   %~1
goto :eof
:bad
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
