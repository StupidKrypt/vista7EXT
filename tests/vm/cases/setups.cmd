@echo off
rem Programs with a setup, each as someone gets it: the setup in Downloads, run without questions, then the program started.
rem setups\list.txt, one line each: name;file;arguments of the setup;program (or -: the file is the program)[;the .exe whose window counts, or -[;the program where some Windows have it elsewhere]]
rem   (.msi files go through msifix, as by double-click)
rem   file: "store:<ID>" or "winget:<name>" is fetched by VistaExt's vxstore.exe ("Get a Store app"); needs the network
rem   VX_VM_NET=1 VX_VM_MEM=6144 vmq.sh setups tests/vm/cases/setups.cmd <vm,...> VistaExtSetup.exe <folder "setups">
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "UI=%S%\bin\x64\vmui.exe"
if not defined ProgramFiles(x86) set "UI=%S%\bin\x86\vmui.exe"
set "T=%USERPROFILE%\Downloads"
set /a OK=0, BAD=0
> "%LOG%" ver
"%UI%" res 1280 1024 >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
if not exist "%T%" md "%T%"
"%ProgramFiles%\VistaExt\vxctl.exe" runtimes get > "%R%\runtimes.txt" 2>&1
call :wait 20
rem (Windows 8.0 starts with its Start screen: Windows key and D bring the desktop; right after logon is too early)
ver | find "6.2." >nul && (echo KEYS meta_l-d>COM1)
call :wait 4
for /f "usebackq tokens=1-6 delims=;" %%a in ("%S%\setups\list.txt") do call :one "%%a" "%%b" "%%c" "%%d" "%%e" "%%f"
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
xcopy "%LOCALAPPDATA%\VistaExt" "%R%\vxuser\" /e /i /q /y >nul 2>&1
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
(echo done)>COM1
shutdown /s /t 5 /f
exit /b
:one
set "N=%~1"
set "F=%T%\%~2"
set "A=%~3"
if "!A!"=="-" set "A="
set "FETCH="
for %%p in (store: winget:) do (echo %~2| findstr /b /i "%%p" >nul && set "FETCH=1")
if defined FETCH (
  "%ProgramFiles%\VistaExt\vxstore.exe" show "%~2" > "%R%\store-%N%.txt" 2>&1
  "%ProgramFiles%\VistaExt\vxstore.exe" get "%~2" >> "%R%\store-%N%.txt" 2>&1
  if errorlevel 1 (>> "%R%\store-%N%.txt" echo exit !errorlevel!)
  set "F="
  for /f "tokens=1* delims=	" %%x in ('findstr /b "FILE" "%R%\store-%N%.txt"') do set "F=%%y"
  if not defined F (set /a BAD+=1 & >> "%LOG%" echo FAIL %N%: not downloaded & goto :eof)
) else copy /y "%S%\setups\%~2" "%T%\" >nul
for %%p in ("%F%") do set "EXT=%%~xp"& set "FN=%%~nxp"
call :wait 12
if "%~4"=="-" (set "X=%F%" & goto run)
rem at most ten minutes for a setup
if /i "%EXT%"==".msi" (start "" "%ProgramFiles%\VistaExt\msifix.exe" /install "%F%" /with !A!) else start "" "%F%" !A!
set "X="
for /l %%n in (1,1,120) do if not defined X (call :wait 6 & call :find "%~4" & if not "%~6"=="" call :find "%~6")
(echo SHOT %N%-setup)>COM1
if not defined X (set /a BAD+=1 & >> "%LOG%" echo FAIL %N%: not installed & "%UI%" list > "%R%\win-%N%.txt" 2>&1 & tasklist > "%R%\tasks-%N%.txt" & goto :eof)
rem (its last files, and its end: MSI packages are done when msifix is)
set "W=%FN%"
if /i "%EXT%"==".msi" set "W=msifix.exe"
for /l %%n in (1,1,60) do (tasklist /nh /fi "imagename eq !W!" | find /i "!W:~0,20!" >nul && call :wait 6)
call :wait 8
:run
for %%p in ("%X%") do set "E=%%~nxp"
if not "%~5"=="" if not "%~5"=="-" set "E=%~5"
taskkill /f /im "%E%" >nul 2>&1
call :wait 3
start "" "%X%"
call :wait 50
rem (one that unpacks itself first can take longer: two minutes more at most)
for /l %%n in (1,1,12) do ("%UI%" list > "%R%\win-%N%.txt" 2>&1 & call :haswin "%E%" "%R%\win-%N%.txt" || call :wait 11)
(echo SHOT %N%)>COM1
call :wait 4
"%UI%" list > "%R%\win-%N%.txt" 2>&1
call :haswin "%E%" "%R%\win-%N%.txt"
if errorlevel 1 (set /a BAD+=1 & >> "%LOG%" echo FAIL %N%: no window) else (set /a OK+=1 & >> "%LOG%" echo ok   %N%: a window)
taskkill /f /t /im "%E%" >nul 2>&1
taskkill /f /im vxwatch.exe >nul 2>&1
call :wait 4
goto :eof
:find
rem (no "for /f" with the path in its command: the bracket of "Program Files (x86)" ends it)
call set "Q=%~1"
for %%q in ("!Q!") do if exist "%%~q" set "X=%%~q"
goto :eof
:wait
ping -n %1 127.0.0.1 >nul
exit /b 0
rem (vmui names a window's process by its number)
:haswin
for /f "tokens=2 delims=," %%p in ('tasklist /nh /fo csv /fi "imagename eq %~1"') do (
  findstr /b /c:"  pid %%~p " %2 >nul && exit /b 0
)
exit /b 1
