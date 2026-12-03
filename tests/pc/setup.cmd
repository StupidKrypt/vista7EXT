@echo off
rem Makes this PC a test PC that can be used over SSH (see README.txt):
rem the SSH server lets in this Windows account only, only with the key in
rem key.txt, and only from the local network; pcdesk shows the screen.
rem Run it as administrator, after installing BvSshServer-Inst.exe.
setlocal enableextensions
cd /d "%~dp0"
set "B=%ProgramFiles%\Bitvise SSH Server"
set "P=%ProgramFiles%\pcdesk"
set "U=%USERNAME%"
if not "%~1"=="" set "U=%~1"

set "ADMIN="
net session >nul 2>&1 && set "ADMIN=1"
if not defined ADMIN fltmc >nul 2>&1 && set "ADMIN=1"
if not defined ADMIN (
    echo Right-click setup.cmd and choose "Run as administrator".
    goto :stop
)
if not exist "%B%\BssCfg.exe" (
    echo Install the SSH server first: BvSshServer-Inst.exe in this folder.
    goto :stop
)
if not exist key.txt (
    echo key.txt is missing: copy the whole folder.
    goto :stop
)
net user "%U%" >nul 2>&1
if errorlevel 1 (
    echo There is no account "%U%" on this PC. Run: setup.cmd "account name"
    goto :stop
)
set "KEY="
for /f "usebackq delims=" %%k in ("key.txt") do set "KEY=%%k"

rem the settings as text, the way "BssCfg settings exportText" writes them.
rem SetDefaults leaves no group that may log in: the account below is the only one.
set "T=%TEMP%\pcssh.txt"
>"%T%"  echo $cfg = new-object -com "Bitvise.BssCfg.967"
>>"%T%" echo $cfg.settings.SetDefaults()
>>"%T%" echo $cfg.settings.windowsFirewall.SetDefaults()
>>"%T%" echo $cfg.settings.windowsFirewall.sshPortsFirewallSetting = 4
>>"%T%" echo $cfg.settings.access.SetDefaults()
>>"%T%" echo $cfg.settings.access.passwordMethod = 1
>>"%T%" echo $cfg.settings.access.kbdiPasswordMethod = 1
>>"%T%" echo $cfg.settings.access.kerberos5Auth = 1
>>"%T%" echo $cfg.settings.access.ntlmAuth = 1
>>"%T%" echo $cfg.settings.access.winAccounts.Clear()
>>"%T%" echo $cfg.settings.access.winAccounts.new.SetDefaults()
>>"%T%" echo $cfg.settings.access.winAccounts.new.winAccount = "%U%"
>>"%T%" echo $cfg.settings.access.winAccounts.new.loginAllowed = 1
>>"%T%" echo $cfg.settings.access.winAccounts.new.auth.SetDefaults()
>>"%T%" echo $cfg.settings.access.winAccounts.new.auth.keys.SetDefaults()
>>"%T%" echo $cfg.settings.access.winAccounts.new.auth.keys.Add("%KEY%")
>>"%T%" echo $cfg.settings.access.winAccounts.NewCommit()
>>"%T%" echo $cfg.settings.Save()
"%B%\BssCfg.exe" settings importText "%T%"
if errorlevel 1 (
    echo The SSH server did not take its settings. Nothing can log in. Tell Claude what is written above.
    goto :stop
)
del "%T%"

if not exist "%P%" md "%P%"
"%P%\pcdesk.exe" remove >nul 2>&1
copy /y pcdesk.exe "%P%\" >nul
"%P%\pcdesk.exe" install
if errorlevel 1 goto :stop

rem no sleeping: an SSH connection does not wake a PC
powercfg -change -standby-timeout-ac 0
powercfg -change -hibernate-timeout-ac 0
powercfg -change -monitor-timeout-ac 0

net stop BvSshServer >nul 2>&1
net start BvSshServer
if errorlevel 1 goto :stop
echo.
echo Done. Tell Claude these two things:
echo   Account: %U%
ipconfig | find "IPv4"
set "OK=1"
:stop
echo.
if not defined PCSETUP_NOPAUSE pause
if defined OK exit /b 0
exit /b 1
