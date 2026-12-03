Make a Windows Vista, 7, 8 or 8.1 PC usable for tests over SSH
==============================================================

Use a PC without anything personal on it. Whoever has the key can do
everything on it: run programs, see the screen, press keys.

On the test PC
1. Connect it to your home network, by cable if you can.
   If Windows asks what kind of network it is, choose Home.
2. Copy this whole folder from the USB stick to the desktop.
3. Run BvSshServer-Inst.exe. Keep what it suggests. When it asks for the
   edition, choose Personal Edition (free for personal use only).
   If its window opens afterwards, close it.
4. Right-click setup.cmd, "Run as administrator".
5. At the end it shows an account name and an IPv4 address such as
   192.168.1.50. Tell Claude both, and which Windows it is.

So that tests can go on after a restart, let Windows sign in by itself:
press Win+R, type netplwiz, untick "Users must enter a user name and
password", OK, and type the password there. Do not tell it to anybody.

What setup.cmd changes
- The SSH server lets in only this one Windows account, only with the key
  that belongs to key.txt, never with a password.
- Windows Firewall lets only PCs on your home network reach it. Do not
  forward a port to this PC in your router.
- pcdesk (Program Files\pcdesk) shows the screen and presses keys. It runs
  only while it is asked for something.
- The PC does not go to sleep by itself while it is plugged in.

To undo it
1. Uninstall "Bitvise SSH Server" in Control Panel, Programs and Features.
2. As administrator: "C:\Program Files\pcdesk\pcdesk.exe" remove
   Then delete the folder C:\Program Files\pcdesk.
3. Set sleeping again in Control Panel, Power Options.
