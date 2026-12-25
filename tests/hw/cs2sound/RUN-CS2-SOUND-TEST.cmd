@echo off
rem Counter-Strike 2 without sound on Vista: run this BEFORE the game (right-click, Run as administrator).
rem It leaves a folder "VistaExt CS2 sound <date>" on the desktop. It never touches the running game.
setlocal enableextensions disabledelayedexpansion
title VistaExt: CS2 sound test
set "HERE=%~dp0"
set "VX=%ProgramFiles%\VistaExt"
if defined ProgramW6432 set "VX=%ProgramW6432%\VistaExt"
net session >nul 2>&1
if errorlevel 1 goto noadmin
if not exist "%VX%\vxpatch.exe" goto novx
set "NOW=%DATE:/=-%_%TIME::=.%"
set "NOW=%NOW: =0%"
set "OUT=%USERPROFILE%\Desktop\VistaExt CS2 sound %NOW%"
if defined VX_SOUND_OUT set "OUT=%VX_SOUND_OUT%"
md "%OUT%" 2>nul
if not exist "%OUT%\" goto nofolder
set "LOG=%OUT%\sound.txt"
set "D=%SystemDrive%\VistaExtSoundTest"
md "%D%" 2>nul
copy /y "%HERE%vxsound.exe" "%D%\vxsound.exe" >nul
copy /y "%HERE%vxsound.exe" "%D%\plain.exe" >nul

echo.
echo  1 of 3: checking the sound system. You will hear several short, quiet beeps.
echo.
ver > "%LOG%"
reg query "HKLM\SOFTWARE\VistaExt" /v Version >> "%LOG%" 2>&1
"%VX%\vxctl.exe" version >> "%LOG%" 2>&1
echo ### devices>> "%LOG%"
"%D%\plain.exe" info >> "%LOG%" 2>&1
echo ### Windows alone>> "%LOG%"
"%D%\plain.exe" ways >> "%LOG%" 2>&1
"%VX%\vxpatch.exe" /q /force /winver:WIN10 "%D%\vxsound.exe" >> "%LOG%" 2>&1
echo ### with VistaExt>> "%LOG%"
"%D%\vxsound.exe" ways >> "%LOG%" 2>&1

rem where the game is
set "G="
if defined VX_SOUND_GAME set "G=%VX_SOUND_GAME%"
if defined G goto found
for /f "tokens=2*" %%a in ('reg query "HKLM\SOFTWARE\Wow6432Node\Valve\Steam" /v InstallPath 2^>nul ^| find "REG_SZ"') do set "ST=%%b"
if exist "%ST%\steamapps\common\Counter-Strike Global Offensive\game\bin\win64\SDL3.dll" set "G=%ST%\steamapps\common\Counter-Strike Global Offensive\game"
if defined G goto found
for %%i in (C D E F G H I J K L M N) do if exist "%%i:\SteamLibrary\steamapps\common\Counter-Strike Global Offensive\game\bin\win64\SDL3.dll" set "G=%%i:\SteamLibrary\steamapps\common\Counter-Strike Global Offensive\game"
:found
echo ### the game: %G%>> "%LOG%"
if not defined G goto play
for %%r in (44100 48000) do for %%d in (wasapi directsound) do "%D%\vxsound.exe" sdl "%G%\bin\win64\SDL3.dll" %%d %%r >> "%LOG%" 2>&1
dir "%G%\bin\win64\SDL3.dll" "%G%\bin\win64\soundsystem.dll" >> "%LOG%" 2>&1

:play
echo ### volume of single programs>> "%LOG%"
reg query "HKCU\Software\Microsoft\Internet Explorer\LowRegistry\Audio\PolicyConfig\PropertyStore" /s >> "%LOG%" 2>&1
sc query Audiosrv >> "%LOG%" 2>&1
sc query MMCSS >> "%LOG%" 2>&1
start "VistaExt sound level" /min cmd /c ""%D%\plain.exe" watch 3600 > "%OUT%\level.txt" 2>&1"
echo  2 of 3: now the game.
echo.
echo   - In Steam: right-click Counter-Strike 2, Properties, Launch options, enter:
echo.
echo         -condebug -insecure
echo.
echo     (-condebug writes the game's own log; -insecure keeps you off VAC servers)
echo   - Close other programs that make sound.
echo   - Start CS2, stay in the menu for a minute, then play a practice match with
echo     bots for a few minutes. Then close the game.
echo.
echo   Leave this window open. When the game is closed, press a key here.
echo.
if not defined VX_SOUND_AUTO pause >nul
if defined VX_SOUND_AUTO ping -n 6 127.0.0.1 >nul

echo  3 of 3: collecting the logs...
taskkill /f /im plain.exe >nul 2>&1
if defined G if exist "%G%\csgo\console.log" copy /y "%G%\csgo\console.log" "%OUT%\console.log" >nul
if defined G if not exist "%G%\csgo\console.log" echo ### no console.log: was -condebug in the launch options?>> "%LOG%"
if exist "%OUT%\console.log" echo ### what the game says about sound>> "%LOG%"
if exist "%OUT%\console.log" findstr /i "audio sound SDL wasapi xaudio" "%OUT%\console.log" >> "%LOG%"
md "%OUT%\vistaext" 2>nul
copy /y "%ProgramData%\VistaExt\*.log" "%OUT%\vistaext\" >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics\*.log" "%OUT%\vistaext\" /i /q /y >nul 2>&1
"%VX%\vxpatch.exe" /q /undo "%D%\vxsound.exe" >nul 2>&1
del /q "%D%\vxsound.exe" "%D%\plain.exe" >nul 2>&1
rd "%D%" >nul 2>&1
echo (complete)>> "%LOG%"
echo.
echo  Done. The folder is on your desktop:
echo  "%OUT%"
echo  You can remove the launch options in Steam again.
goto end
:noadmin
echo  Please right-click this file and choose "Run as administrator".
goto end
:novx
echo  VistaExt is not installed. Install the new version first, then run this again.
goto end
:nofolder
echo  The folder on the desktop could not be made: "%OUT%"
:end
echo.
if not defined VX_SOUND_AUTO pause
