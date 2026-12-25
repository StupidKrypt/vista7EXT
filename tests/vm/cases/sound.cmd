@echo off
rem Does sound come out as SDL3 makes it (Counter-Strike 2)? tests/hw/cs2sound/vxsound.c, first with
rem Windows alone, then with VistaExt. Needs a VM with a sound card that writes to a file (never the
rem PC's own sound). Files: VistaExtSetup.exe vxsound.exe vxsound32.exe SDL3.dll
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
set "D=%SystemDrive%\snd"
md "%D%"
copy /y "%S%\vxsound.exe" "%D%\" >nul
copy /y "%S%\SDL3.dll" "%D%\" >nul
"%D%\vxsound.exe" wait 200 >> "%LOG%" 2>&1
"%D%\vxsound.exe" info >> "%LOG%" 2>&1
set /a BAD=0
>> "%LOG%" echo ### Windows alone
"%D%\vxsound.exe" ways > "%R%\ways-alone.txt" 2>&1
>> "%LOG%" echo ### (IAudioClient3, Windows alone, for comparison: not counted)
"%D%\vxsound.exe" client3 > "%R%\client3-alone.txt" 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 "%D%\vxsound.exe" >nul
>> "%LOG%" echo ### with VistaExt
for %%b in ("" 32) do (
    copy /y "%S%\vxsound%%~b.exe" "%D%\" >nul 2>&1 && (
        "%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 "%D%\vxsound%%~b.exe" >nul
        "%D%\vxsound%%~b.exe" client3 >> "%LOG%" 2>&1
    )
)
"%D%\vxsound.exe" ways >> "%LOG%" 2>&1
for %%r in (48000 44100) do for %%d in (wasapi directsound) do "%D%\vxsound.exe" sdl "%D%\SDL3.dll" %%d %%r >> "%LOG%" 2>&1
for /f %%n in ('find /c "FAIL" ^< "%LOG%"') do set BAD=%%n
for /f %%n in ('find /c "  ok " ^< "%LOG%"') do set OK=%%n
(echo SHOT end)>COM1
ping -n 4 127.0.0.1 >nul
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
