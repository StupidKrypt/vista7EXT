/* known.h - programs known to need a setting of their own: a list, not code.
 *
 * Everything VistaExt can find out by itself it finds out by rule (recommend.c:
 * Chromium, the Windows a program's header names; refusal.h: what it says when it
 * refuses). Here is only what no rule can see, with the reason and where it was seen.
 * vxp_recommend saves the setting like any other recommended one: it shows in
 * VistaExt's window, and the user's own, or one for the program's folder, counts more.
 *     VX_KNOWN(file name, setting) */
#ifndef VX_KNOWN_H
#define VX_KNOWN_H

/* OBS Studio (obs32.exe: up to 27) does not refuse Windows below 10 and chooses its ways by
 * the version it is told. The real one: display capture by GDI on Vista and 7 and by desktop
 * duplication on 8 and 8.1, windows by GDI, sound through WASAPI. Told
 * Windows 10 it takes ways that only Windows 10 has (read in the source of 33.0.3; the first two
 * seen under Wine):
 *   - browser and Office windows through Windows.Graphics.Capture: black, and a
 *     call to address 0 where libobs-winrt.dll did not load (plugins/win-capture/
 *     window-capture.c, choose_method and wc_width);
 *   - display capture by duplication on Vista and 7, which have none: black (plugin-main.c);
 *   - on 8.1 sound through RTWorkQ, which "silently fails to capture Desktop
 *     Audio" there (win-wasapi.cpp's own comment). */
#define VX_KNOWN_PROGRAMS \
    VX_KNOWN(L"obs64.exe", L"REAL") \
    VX_KNOWN(L"obs32.exe", L"REAL")

#endif
