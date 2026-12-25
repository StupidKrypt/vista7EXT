@echo off
rem The CS2 sound test kit (tests/hw/cs2sound) as a user runs it, with a stand-in for the game's folder
rem (SDL's own SDL3.dll), and the conversion for 32-bit programs.
rem Files: VistaExtSetup.exe, the kit's folder, vxsound32.exe SDL3.dll. VM with a sound card into a file.
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
set "LOG=%R%\results.txt"
> "%LOG%" ver
set /a OK=0, BAD=0
"%S%\CS2 sound test\vxsound.exe" wait 200 >> "%LOG%" 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
set "ST=%ProgramFiles(x86)%\Steam"
set "G=!ST!\steamapps\common\Counter-Strike Global Offensive\game"
md "!G!\bin\win64"
md "!G!\csgo"
copy /y "%S%\SDL3.dll" "!G!\bin\win64\" >nul
> "!G!\csgo\console.log" echo [SoundSystem] SDL Audio Device: Speakers (status: 1, driver: wasapi)
reg add "HKLM\SOFTWARE\Wow6432Node\Valve\Steam" /v InstallPath /t REG_SZ /d "!ST!" /f >nul
md "%USERPROFILE%\Desktop\My tests (1) & more"
xcopy "%S%\CS2 sound test" "%USERPROFILE%\Desktop\My tests (1) & more\" /y /q >nul
set "VX_SOUND_AUTO=1"
call "%USERPROFILE%\Desktop\My tests (1) & more\RUN-CS2-SOUND-TEST.cmd" > "%R%\screen.txt" 2>&1
set "O="
for /d %%d in ("%USERPROFILE%\Desktop\VistaExt CS2 sound *") do set "O=%%d"
xcopy "!O!" "%R%\kit\" /e /i /q /y >nul
call :want "the kit is complete" "(complete)" "%R%\kit\sound.txt"
call :want "it found the game" "game: !ST!" "%R%\kit\sound.txt"
call :want "SDL3 at 44100 Hz plays" "ok   SDL3 wasapi, asked for 44100 Hz" "%R%\kit\sound.txt"
call :want "the game's log is there" "driver: wasapi" "%R%\kit\console.log"
call :want "the level was watched" "level" "%R%\kit\level.txt"
if exist "%SystemDrive%\VistaExtSoundTest" (call :fail "it cleaned up") else call :pass "it cleaned up"
md "%SystemDrive%\s32"
copy /y "%S%\vxsound32.exe" "%SystemDrive%\s32\" >nul
"%ProgramFiles%\VistaExt\vxpatch.exe" /q /force /winver:WIN10 "%SystemDrive%\s32\vxsound32.exe" >nul
"%SystemDrive%\s32\vxsound32.exe" ways > "%R%\ways32.txt" 2>&1
type "%R%\ways32.txt" >> "%LOG%"
call :want "32-bit programs: every way plays" "ways: 0 failed" "%R%\ways32.txt"
>> "%LOG%" echo RESULT: !OK! passed, !BAD! failed
shutdown /s /t 3 /f
exit /b
:want
find "%~2" "%~3" >nul 2>&1 && (call :pass "%~1") || call :fail "%~1"
goto :eof
:pass
set /a OK+=1
>> "%LOG%" echo ok   %~1
goto :eof
:fail
set /a BAD+=1
>> "%LOG%" echo FAIL %~1
goto :eof
