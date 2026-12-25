@echo off
rem Browsers and programs made with them, with their own sandbox ON (Chromium, Electron,
rem CEF, Gecko): does a page do everything (tests/vm/web/page.html), are the children really
rem in the sandbox (tests/vm/sbxlist.c), and do they stay?
rem   tests/vm/web/run.sh <label> <vm,...> <list> [minutes]     (serves the page, makes the CD)
rem The list, \vxvm\web.txt, one program per line:
rem   <name>;<folder in \vxvm>;<its .exe>;<set up: hand, auto, debug or none>;<page or app>;<arguments>
rem   hand: vxpatch /winver:WIN10 and no switches; auto: in Program Files, set up by the service;
rem   debug: as hand, and its children run under a debugger (debug-<name>.txt);
rem   none: VistaExt is told nothing. @URL@, @DATA@, @APPDIR@ and @EAPP@ (web/eapp) in the arguments are replaced.
rem \vxvm\minutes.txt: how long each program is watched after its page is done.
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
set "VX=%ProgramFiles%\VistaExt"
set "OSA=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "OSA=x64"
set "W=%SystemDrive%\vxweb"
set /a OK=0, BAD=0
mkdir "%W%" 2>nul
> "%LOG%" echo Browsers with their own sandbox on
ver >> "%LOG%"
copy /y "%CDR%\vxvm\sbxlist-%OSA%.exe" "%W%\sbxlist.exe" >nul
copy /y "%CDR%\vxvm\bin\%OSA%\*.exe" "%W%\" >nul
copy /y "%CDR%\vxvm\vxdbg-%OSA%.exe" "%W%\vxdbg.exe" >nul
if exist "%CDR%\vxvm\eapp" xcopy "%CDR%\vxvm\eapp" "%W%\eapp\" /e /i /q /y >nul
set "BASE="
for /f "usebackq delims=" %%u in ("%CDR%\vxvm\base.txt") do set "BASE=%%u"
rem (the machines may run at the same time: each reports under its own name)
for %%v in (6.0 6.1 6.2 6.3) do ver | find " %%v." >nul && set "BASE=!BASE!-%%v-%OSA%"
set "MINUTES=0"
if exist "%CDR%\vxvm\minutes.txt" for /f "usebackq delims=" %%u in ("%CDR%\vxvm\minutes.txt") do set "MINUTES=%%u"
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Network\NewNetworkWindowOff" /f >nul 2>&1
rem crash dumps of anything, for the evidence
reg add "HKLM\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps" /v DumpFolder /t REG_EXPAND_SZ /d "%W%\dumps" /f >nul 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows\Windows Error Reporting" /v DontShowUI /t REG_DWORD /d 1 /f >nul 2>&1
>> "%SystemRoot%\System32\drivers\etc\hosts" echo.
>> "%SystemRoot%\System32\drivers\etc\hosts" echo 10.0.2.2 a.vxtest
>> "%SystemRoot%\System32\drivers\etc\hosts" echo 10.0.2.2 b.vxtest
rem (Windows 7 covers the screen with "out of support" at some sign-in)
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\EOSNotify" /v DiscontinueEOS /t REG_DWORD /d 1 /f >nul 2>&1
rem nothing may switch a sandbox off from outside
for /f "tokens=1 delims==" %%v in ('set MOZ_ 2^>nul') do set "%%v="
"%W%\vmui.exe" res 1280 800 >nul 2>&1

start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
call :say "VistaExtSetup.exe /quiet: exit code !errorlevel!"
if not exist "%VX%\vxpatch.exe" call :fail "VistaExt did not install" & goto :end
for /f "usebackq tokens=1-5* delims=;" %%a in ("%CDR%\vxvm\web.txt") do call :one "%%a" "%%b" "%%c" "%%d" "%%e" "%%f"
goto :end

:one
set "N=%~1"
set "HOW=%~4"
set "KIND=%~5"
set "ARGS=%~6"
call :say "### !N! (!HOW!)"
set "D=%SystemDrive%\vxprog\!N!"
if "!HOW!"=="auto" set "D=%ProgramFiles%\VXT-!N!"
xcopy "%CDR%\vxvm\%~2" "!D!\" /e /i /q /y /h >nul
attrib -r "!D!\*" /s /d >nul
set "EXE=!D!\%~3"
for %%x in ("!EXE!") do set "IMG=%%~nxx"
if /i "!IMG!"=="firefox.exe" (
    mkdir "!D!\distribution" 2>nul
    > "!D!\distribution\policies.json" echo {"policies": {"SkipTermsOfUse": true, "DontCheckDefaultBrowser": true, "OverrideFirstRunPage": ""}}
)
if not "!HOW!"=="auto" if not "!HOW!"=="none" "%VX%\vxpatch.exe" /q /force /winver:WIN10 "!EXE!" >> "%LOG%" 2>&1
if "!HOW!"=="auto" (
    set "THERE="
    for /l %%n in (1,1,18) do if not defined THERE (
        "%VX%\vxctl.exe" list 2>nul | find /i "VXT-!N!" >nul && set "THERE=1"
        if not defined THERE ping -n 11 127.0.0.1 >nul
    )
    rem (the folder's settings come first, its programs one after the other: Edge's own was the last, 9 s later)
    set "THERE="
    for /l %%n in (1,1,30) do if not defined THERE (
        findstr /i /c:"VXT-!N!\%~3: set up for VistaExt" "%ProgramData%\VistaExt\*.log" "%ProgramData%\VistaExt Diagnostics\*.log" >nul 2>&1 && set "THERE=1"
        if not defined THERE ping -n 3 127.0.0.1 >nul
    )
)
reg query "HKLM\SOFTWARE\VistaExt\Layers" 2>nul | find /i "\!N!\" >> "%LOG%"
if "!HOW!"=="auto" reg query "HKLM\SOFTWARE\VistaExt\Layers" 2>nul | find /i "VXT-!N!" >> "%LOG%"
set "DATA=%W%\data-!N!"
rem Firefox keeps a page's sound silent until somebody clicks; Chromium takes a switch for that
md "!DATA!" 2>nul
> "!DATA!\user.js" echo user_pref("media.autoplay.default", 0);
>> "!DATA!\user.js" echo user_pref("media.autoplay.blocking_policy", 0);
set "URL=!BASE!-!N!/page.html"
if not "!MINUTES!"=="0" set "URL=!URL!#soak"
if defined ARGS (
    for %%u in ("!URL!") do set "ARGS=!ARGS:@URL@=%%~u!"
    for %%u in ("!DATA!") do set "ARGS=!ARGS:@DATA@=%%~u!"
    for %%u in ("!D!") do set "ARGS=!ARGS:@APPDIR@=%%~u!"
    for %%u in ("%W%\eapp") do set "ARGS=!ARGS:@EAPP@=%%~u!"
)
set "MOZ_LOG="
set "MOZ_LOG_FILE="
if /i "!IMG!"=="firefox.exe" (
    set "MOZ_LOG=sync,SandboxBroker:4"
    set "MOZ_LOG_FILE=%R%\moz-!N!.log"
    mkdir "!DATA!" 2>nul
)
set "VX_TRACE="
if "!HOW!"=="debug" set "VX_TRACE=1"
> "%W%\go.cmd" echo @"!EXE!" !ARGS! ^> "%R%\out-!N!.txt" 2^>^&1
rem debug: with every process it starts under a debugger (vxdbg.c: starts, ends, crashes, what they say)
if "!HOW!"=="debug" > "%W%\go.cmd" echo @"%W%\vxdbg.exe" 120 "%VX%\vxrun.exe" "!IMG!" "!EXE!" !ARGS! ^> "%R%\debug-!N!.txt" 2^>^&1
rem a name that begins with nobox: Gecko's own switches for no sandbox, to compare
for %%v in (CONTENT GMP GPU RDD SOCKET_PROCESS UTILITY) do if "!N:~0,5!"=="nobox" (set "MOZ_DISABLE_%%v_SANDBOX=1") else set "MOZ_DISABLE_%%v_SANDBOX="
rem one that begins with nogpu: only the graphics process without
if "!N:~0,5!"=="nogpu" set "MOZ_DISABLE_GPU_SANDBOX=1"
start "" /b /d "!D!" cmd /c call "%W%\go.cmd"
if "!KIND!"=="page" (
    rem (the page's title begins with VXWEB from the start: wait for what it says at the end)
    set "T="
    for /l %%n in (1,1,40) do if not defined T (
        "%W%\vmui.exe" list > "%W%\windows.txt" 2>nul
        find "VXWEB ALLOK" "%W%\windows.txt" >nul && set "T=ok"
        find "VXWEB BAD" "%W%\windows.txt" >nul && set "T=bad"
        find "VXWEB SOAK" "%W%\windows.txt" >nul && set "T=ok"
        if not defined T ping -n 5 127.0.0.1 >nul
    )
    if "!T!"=="ok" (call :pass "!N!: the page did everything") else call :fail "!N!: the page did not do everything"
) else (
    ping -n 91 127.0.0.1 >nul
)
taskkill /f /im EOSNotify.exe >nul 2>&1
2>nul >COM1 echo SHOT !N!
"%W%\vmui.exe" list > "%R%\windows-!N!.txt" 2>&1
findstr "VXWEB" "%R%\windows-!N!.txt" >> "%LOG%" 2>nul
call :children first
rem a page that did not come: where each thread of its processes waits
if "!KIND!"=="page" if not "!T!"=="ok" if not "!HOW!"=="debug" for /f "tokens=2" %%p in ('findstr /r /c:" renderer " /c:" tab " "%W%\kids.txt"') do "%W%\vxdbg.exe" 8 -p %%p >> "%R%\stacks-!N!.txt" 2>&1
if not "!MINUTES!"=="0" (
    set "PIDS="
    > "%R%\soak-!N!.txt" echo each minute
    for /l %%m in (1,1,!MINUTES!) do (
        ping -n 61 127.0.0.1 >nul
        >> "%R%\soak-!N!.txt" echo == minute %%m !TIME!
        "%W%\sbxlist.exe" "!IMG!" >> "%R%\soak-!N!.txt" 2>&1
        set /a TEN=%%m %% 10
        if "!TEN!"=="0" (2>nul >COM1 echo SHOT !N!-min%%m)
    )
    call :children last
) else ping -n 11 127.0.0.1 >nul
call :children end
rem the same processes as at the first look? one that crashed has another number now
fc "%W%\pids-first.txt" "%W%\pids-end.txt" > "%W%\fc.txt" 2>&1
if errorlevel 1 (
    call :say "  the processes changed (for a page that is right when it loads frames of its own):"
    type "%W%\fc.txt" >> "%LOG%"
)
taskkill /f /im "!IMG!" >nul 2>&1
ping -n 4 127.0.0.1 >nul
xcopy "!DATA!\chrome_debug.log" "%R%\data-!N!\" /i /q /y >nul 2>&1
for /r "!DATA!" %%f in (*.dmp) do if exist "%%f" (
    call :fail "!N!: a crash dump %%~nxf"
    xcopy "%%f" "%R%\data-!N!\" /i /q /y >nul 2>&1
)
goto :eof

:children
"%W%\sbxlist.exe" "!IMG!" > "%W%\kids.txt" 2>&1
set "BOXED=!errorlevel!"
if "%1"=="first" (
    type "%W%\kids.txt" >> "%LOG%"
    copy /y "%W%\kids.txt" "%R%\kids-!N!.txt" >nul
    > "%R%\map-!N!.txt" echo private memory
    for /f "tokens=2" %%p in ('findstr /b "pid" "%W%\kids.txt"') do "%W%\sbxlist.exe" /map %%p >> "%R%\map-!N!.txt" 2>&1
)
for /f "tokens=2,6" %%p in ('findstr /c:"box=" "%W%\kids.txt"') do >> "%W%\pids-%1.new" echo %%p
if exist "%W%\pids-%1.new" (move /y "%W%\pids-%1.new" "%W%\pids-%1.txt" >nul) else type nul > "%W%\pids-%1.txt"
if not "%1"=="first" if not "%1"=="last" goto :eof
rem an Electron program can start its own pages without a sandbox ("sandbox: false", Obsidian):
rem then only they have the switch, not the program's first process
set "OWN="
findstr /r /c:" browser .*NOSANDBOX" "%W%\kids.txt" >nul || findstr /c:"NOSANDBOX" "%W%\kids.txt" >nul && set "OWN=1"
if defined OWN call :say "  !N! (%1): the program itself starts its pages without a sandbox"
rem a page's script runs in a child: --type=renderer, or Gecko's tab/web
if not defined OWN findstr /r /c:" renderer .*box=yes" /c:" tab .*box=yes" "%W%\kids.txt" >nul && (call :pass "!N! (%1): what runs the page is in the sandbox") || call :fail "!N! (%1): no page process in the sandbox"
if not defined OWN findstr /r /c:" renderer .*box=no" /c:" renderer .*box=part" /c:" tab .*box=no" /c:" tab .*box=part" "%W%\kids.txt" >nul && call :fail "!N! (%1): a page process is NOT in the sandbox"
findstr /b "pid" "%W%\kids.txt" >nul || (call :fail "!N! (%1): no process of the program is there" & goto :eof)
findstr /r /c:" browser .*NOSANDBOX" "%W%\kids.txt" >nul && (call :fail "!N! (%1): a command line switches the sandbox off") || call :pass "!N! (%1): no switch against the sandbox"
goto :eof

:pass
set /a OK+=1
call :say "  ok   %~1"
goto :eof
:fail
set /a BAD+=1
call :say "  FAIL %~1"
goto :eof
:say
rem (delayed: the text may have brackets)
set "M=%~1"
>> "%LOG%" echo !M!
2>nul >COM1 echo !M!
goto :eof

:end
wevtutil qe Application /c:80 /rd:true /f:text > "%R%\events-app.txt" 2>nul
xcopy "%W%\dumps\*.dmp" "%R%\dumps\" /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1
call :say "RESULT: !OK! passed, !BAD! failed"
(echo done)>COM1
shutdown /s /t 5 /f
exit /b 0
