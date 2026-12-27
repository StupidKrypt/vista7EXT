/* vt.c - Windows 10's screen codes on the console of Vista to 8.1.
 *
 * Windows 10's console understands the escape codes of Unix terminals once a program sets
 * ENABLE_VIRTUAL_TERMINAL_PROCESSING. The older ones refuse that flag, and print the codes as text when
 * a program sends them all the same (opencode's screen, 2026-12-25). Here the flag is taken, and from then
 * on what THIS program writes to the console is translated: the codes are carried out with the functions
 * the old console has. A program that never sets the flag is not touched, and neither are files and pipes.
 * Written from Microsoft Learn, "Console Virtual Terminal Sequences", and ECMA-48.
 *
 * Not taken: ENABLE_VIRTUAL_TERMINAL_INPUT (0x200 of an input handle). It stays refused, because nothing
 * here turns keys into codes; programs then read keys the older way (libuv does).
 * Colours: the sixteen the console has; the nearest one is used for all others. */
#include "kernelvx_int.h"

#define VT_ON      4                    /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */
#define VT_NO_CR   8                    /* DISABLE_NEWLINE_AUTO_RETURN */
#define NONE       (-1)                 /* the console's own colour */
#define RGB_BIT    0x1000000

static volatile LONG g_on;              /* the flags the program has set, 0: nothing here does anything */
static CRITICAL_SECTION g_cs;
static volatile LONG g_cs_state;

static HANDLE g_alt;                    /* the "other screen" (?1049), a screen buffer of its own */
static HANDLE g_main;                   /* the handle that was active before it */
static COORD g_main_cur;
static WORD g_plain = 7;                /* the colours before any code */
static int g_fg = NONE, g_bg = NONE, g_bold, g_rev, g_hide, g_under;
static int g_top = -1, g_bot;           /* the part that scrolls, lines of the window */
static COORD g_saved, g_wrap_at;
static BOOL g_wrap, g_nowrap;           /* a letter was put into the last column; ?7l */
static WCHAR g_last;                    /* for CSI b */

static UINT g_cp;                       /* the code page the program asked for, if that was UTF-8 */
static BOOL g_raster;                   /* the console's letters are the old bitmap ones */

static enum { TEXT, ESC, ESC_SKIP, CSI, STR, STR_ESC } g_st;
static WCHAR g_buf[256];                /* a code's text so far */
static int g_n;
static BOOL g_osc;
static BYTE g_part[4];                  /* a UTF-8 letter whose rest has not come yet */
static int g_parts;

static void lock(void)
{
    if (InterlockedCompareExchange(&g_cs_state, 1, 0) == 0) { InitializeCriticalSection(&g_cs); g_cs_state = 2; }
    while (g_cs_state != 2) Sleep(0);
    EnterCriticalSection(&g_cs);
}
static void unlock(void) { LeaveCriticalSection(&g_cs); }

/* ---- colours ------------------------------------------------------------------------------------------- */
static const BYTE g_pal[16][3] = {       /* in the console's order: blue 1, green 2, red 4, bright 8 */
    { 0, 0, 0 }, { 0, 0, 128 }, { 0, 128, 0 }, { 0, 128, 128 }, { 128, 0, 0 }, { 128, 0, 128 }, { 128, 128, 0 }, { 192, 192, 192 },
    { 128, 128, 128 }, { 0, 0, 255 }, { 0, 255, 0 }, { 0, 255, 255 }, { 255, 0, 0 }, { 255, 0, 255 }, { 255, 255, 0 }, { 255, 255, 255 } };

static int swap_rb(int c) { return (c & 10) | (c & 1) << 2 | (c & 4) >> 2; }     /* the codes' order: red 1, blue 4 */

static int nearest(int rgb)
{
    int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255, i, best = 0, d, bd = 0x7FFFFFFF;
    for (i = 0; i < 16; i++) {
        int x = r - g_pal[i][0], y = g - g_pal[i][1], z = b - g_pal[i][2];
        d = 3 * x * x + 6 * y * y + z * z;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}
static int light(int rgb) { return (rgb >> 16 & 255) * 3 + (rgb >> 8 & 255) * 6 + (rgb & 255); }

static int from_256(int n)
{
    static const BYTE step[6] = { 0, 95, 135, 175, 215, 255 };
    if (n < 16) return swap_rb(n & 7) | (n & 8);
    if (n < 232) { n -= 16; return RGB_BIT | step[n / 36] << 16 | step[n / 6 % 6] << 8 | step[n % 6]; }
    n = 8 + (n - 232) * 10;
    return RGB_BIT | n << 16 | n << 8 | n;
}

static WORD attr(void)
{
    int f = g_fg == NONE ? g_plain & 15 : g_fg & RGB_BIT ? nearest(g_fg) : g_fg;
    int b = g_bg == NONE ? g_plain >> 4 & 15 : g_bg & RGB_BIT ? nearest(g_bg) : g_bg;
    if (g_bold && !(g_fg & RGB_BIT && g_fg != NONE)) f |= 8;
    if (f == b && g_fg != g_bg && (g_fg != NONE && g_fg & RGB_BIT)) {      /* two colours fell on one: keep it readable */
        int lf = light(g_fg), lb = g_bg != NONE && g_bg & RGB_BIT ? light(g_bg) : light(g_pal[b][0] << 16 | g_pal[b][1] << 8 | g_pal[b][2]);
        if (lf > lb) f = b == 0 ? 8 : b == 8 ? 7 : 15;
        else if (lf < lb) f = b == 15 ? 7 : b == 7 ? 8 : 0;
    }
    if (g_rev) { int t = f; f = b; b = t; }
    if (g_hide) f = b;
    return (WORD)(f | b << 4 | (g_under ? COMMON_LVB_UNDERSCORE : 0));
}

/* ---- the screen ----------------------------------------------------------------------------------------- */
typedef struct { HANDLE h; CONSOLE_SCREEN_BUFFER_INFO b; int x, y, w, rows; WORD a; } scr;      /* y: a line of the window */

static int top(const scr *s) { return g_top >= 0 && g_bot < s->rows ? g_top : 0; }
static int bot(const scr *s) { return g_top >= 0 && g_bot < s->rows ? g_bot : s->rows - 1; }
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static COORD pos(const scr *s, int x, int y) { COORD c; c.X = (SHORT)x; c.Y = (SHORT)(s->b.srWindow.Top + y); return c; }

static void fill(scr *s, int x, int y, int n)
{
    DWORD d;
    if (n <= 0) return;
    FillConsoleOutputCharacterW(s->h, ' ', n, pos(s, x, y), &d);
    FillConsoleOutputAttribute(s->h, s->a, n, pos(s, x, y), &d);
}

/* lines a..b of the window move by n (up: more than 0) */
static void roll(scr *s, int a, int b, int n)
{
    SMALL_RECT r;
    CHAR_INFO ci;
    if (!n || a > b) return;
    if (n > b - a || -n > b - a) { for (; a <= b; a++) fill(s, 0, a, s->w); return; }
    r.Left = 0; r.Right = (SHORT)(s->w - 1); r.Top = (SHORT)(s->b.srWindow.Top + a); r.Bottom = (SHORT)(s->b.srWindow.Top + b);
    ci.Char.UnicodeChar = ' '; ci.Attributes = s->a;
    ScrollConsoleScreenBufferW(s->h, &r, &r, pos(s, 0, a - n), &ci);
}
/* part of a line moves by n to the right (left: less than 0) */
static void push(scr *s, int n)
{
    SMALL_RECT r;
    CHAR_INFO ci;
    int left = s->w - s->x;
    if (n >= left || -n >= left) { fill(s, s->x, s->y, left); return; }
    r.Left = (SHORT)s->x; r.Right = (SHORT)(s->w - 1); r.Top = r.Bottom = (SHORT)(s->b.srWindow.Top + s->y);
    ci.Char.UnicodeChar = ' '; ci.Attributes = s->a;
    ScrollConsoleScreenBufferW(s->h, &r, &r, pos(s, s->x + n, s->y), &ci);
}

static void down(scr *s)
{
    if (s->y != bot(s)) { if (s->y < s->rows - 1) s->y++; return; }
    if (top(s) == 0 && bot(s) == s->rows - 1) {                  /* the whole window: what leaves it stays in the buffer */
        if (s->b.srWindow.Bottom + 1 < s->b.dwSize.Y) {
            SMALL_RECT one = { 0, 1, 0, 1 };
            if (SetConsoleWindowInfo(s->h, FALSE, &one)) { s->b.srWindow.Top++; s->b.srWindow.Bottom++; fill(s, 0, s->y, s->w); return; }
        } else {
            SMALL_RECT r;
            CHAR_INFO ci;
            COORD to = { 0, -1 };
            r.Left = 0; r.Top = 0; r.Right = (SHORT)(s->b.dwSize.X - 1); r.Bottom = (SHORT)(s->b.dwSize.Y - 1);
            ci.Char.UnicodeChar = ' '; ci.Attributes = s->a;
            if (ScrollConsoleScreenBufferW(s->h, &r, NULL, to, &ci)) return;
        }
    }
    roll(s, top(s), bot(s), 1);
}

static BOOL look(HANDLE h, scr *s)
{
    if (!GetConsoleScreenBufferInfo(h, &s->b)) return FALSE;
    s->h = h;
    s->w = s->b.dwSize.X;
    s->rows = s->b.srWindow.Bottom - s->b.srWindow.Top + 1;
    s->x = s->b.dwCursorPosition.X;
    s->y = s->b.dwCursorPosition.Y - s->b.srWindow.Top;
    if (s->y >= s->rows) {                                         /* below the window: Windows would show it there */
        SMALL_RECT d = { 0, 0, 0, 0 };
        d.Top = d.Bottom = (SHORT)(s->y - s->rows + 1);
        if (SetConsoleWindowInfo(h, FALSE, &d)) { s->b.srWindow.Top += d.Top; s->b.srWindow.Bottom += d.Top; }
        s->y = s->rows - 1;
    }
    s->y = clamp(s->y, 0, s->rows - 1);
    s->a = attr();
    return TRUE;
}

/* how many columns a letter takes. Consoles of East Asian Windows give wide letters their two themselves */
static int columns(unsigned c)
{
    if ((c >= 0x300 && c < 0x370) || (c >= 0x200B && c <= 0x200F) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || (c >= 0x1F3FB && c <= 0x1F3FF)) return 0;
    if ((c >= 0x1100 && c < 0x1160) || (c >= 0x2E80 && c < 0xA4D0 && c != 0x303F) || (c >= 0xAC00 && c < 0xD7A4) || (c >= 0xF900 && c < 0xFB00) ||
        (c >= 0xFE30 && c < 0xFE70) || (c >= 0xFF00 && c < 0xFF61) || (c >= 0xFFE0 && c < 0xFFE7) || (c >= 0x1F300 && c < 0x1F650) || (c >= 0x1F680 && c < 0x1F700) ||
        (c >= 0x1F900 && c < 0x1FA00) || (c >= 0x20000 && c < 0x40000)) return 2;
    return 1;
}

/* The bitmap font has the letters of one old code page. Asked for others Windows picks something at random
 * or "?": the ones modern screens are drawn with get their nearest relative instead. */
static WCHAR relative(WCHAR c)
{
    static const WCHAR t[] = L"\x2503\x2502\x2501\x2500\x2579'\x257B,\x2578-\x257A-\x2026.\x2022\x00B7\x25CF\x00B7\x25E6\x00B7\x2713\x221A\x2714\x221A\x2717x\x2718x\x276F>\x203A>\x2039<"
        L"\x2019'\x2018'\x201C\"\x201D\"\x2013-\x2014-\x25A1\x25A0\x2B1D\x00B7\x256D\x250C\x256E\x2510\x256F\x2518\x2570\x2514\x250F\x250C\x2513\x2510\x2517\x2514\x251B\x2518\x2581_\x2594\x00AF\x258F\x2502\x2595\x2502\x258E\x258C\x2190<\x2192>";
    const WCHAR *p;
    char b[4];
    BOOL no = FALSE;
    if (c < 128) return c;
    if (WideCharToMultiByte(GetOEMCP(), WC_NO_BEST_FIT_CHARS, &c, 1, b, 4, NULL, &no) && !no) return c;       /* the font has it */
    if (c >= 0x2800 && c < 0x2900) return c == 0x2800 ? ' ' : 0xB7;               /* the dots progress marks are made of */
    for (p = t; *p; p += 2) if (*p == c) return p[1];
    return c;
}

static void flush(scr *s, WCHAR *run, int *n, int x)
{
    DWORD d;
    if (!*n) return;
    WriteConsoleOutputCharacterW(s->h, run, *n, pos(s, x, s->y), &d);
    FillConsoleOutputAttribute(s->h, s->a, *n, pos(s, x, s->y), &d);
    *n = 0;
}

/* ---- the codes ------------------------------------------------------------------------------------------ */
static void answer(const WCHAR *t)                                /* as typed keys, as Windows 10 does */
{
    HANDLE in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    INPUT_RECORD r[32];
    DWORD n = 0, d;
    if (in == INVALID_HANDLE_VALUE) return;
    vx_memset(r, 0, sizeof(r));
    for (; *t && n < 32; t++, n++) {
        r[n].EventType = KEY_EVENT;
        r[n].Event.KeyEvent.bKeyDown = TRUE;
        r[n].Event.KeyEvent.wRepeatCount = 1;
        r[n].Event.KeyEvent.uChar.UnicodeChar = *t;
    }
    WriteConsoleInputW(in, r, n, &d);
    CloseHandle(in);
}

static void show_cursor(HANDLE h, BOOL on)
{
    CONSOLE_CURSOR_INFO c;
    if (GetConsoleCursorInfo(h, &c)) { c.bVisible = on; SetConsoleCursorInfo(h, &c); }
}

static void place(scr *s) { SetConsoleCursorPosition(s->h, pos(s, s->x, s->y)); }

static void other_screen(scr *s, BOOL on)
{
    if (on && !g_alt) {
        SMALL_RECT one = { 0, 0, 0, 0 }, all = { 0, 0, 0, 0 };
        COORD size;
        CONSOLE_CURSOR_INFO ci;
        HANDLE h = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CONSOLE_TEXTMODE_BUFFER, NULL);
        if (h == INVALID_HANDLE_VALUE) return;
        size.X = (SHORT)(s->b.srWindow.Right - s->b.srWindow.Left + 1); size.Y = (SHORT)s->rows;
        all.Right = size.X - 1; all.Bottom = size.Y - 1;
        SetConsoleWindowInfo(h, TRUE, &one);                      /* the buffer cannot be smaller than its window */
        SetConsoleScreenBufferSize(h, size);
        SetConsoleWindowInfo(h, TRUE, &all);
        place(s);
        g_main = s->h; g_main_cur = pos(s, s->x, s->y);
        if (GetConsoleCursorInfo(s->h, &ci)) SetConsoleCursorInfo(h, &ci);
        if (!SetConsoleActiveScreenBuffer(h)) { CloseHandle(h); return; }
        g_alt = h; g_top = -1;
        look(h, s);
    } else if (!on && g_alt) {
        CONSOLE_CURSOR_INFO ci;
        BOOL c = GetConsoleCursorInfo(g_alt, &ci);
        SetConsoleActiveScreenBuffer(g_main);
        CloseHandle(g_alt);
        g_alt = NULL; g_top = -1;
        if (c) SetConsoleCursorInfo(g_main, &ci);
        SetConsoleCursorPosition(g_main, g_main_cur);
        look(g_main, s);
    }
}

static void colours(const int *p, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        int v = p[i] < 0 ? 0 : p[i], *to = v == 38 ? &g_fg : &g_bg;
        if (v == 0) { g_fg = g_bg = NONE; g_bold = g_rev = g_hide = g_under = 0; }
        else if (v == 1) g_bold = 1;
        else if (v == 4) g_under = 1;
        else if (v == 7) g_rev = 1;
        else if (v == 8) g_hide = 1;
        else if (v == 22) g_bold = 0;
        else if (v == 24) g_under = 0;
        else if (v == 27) g_rev = 0;
        else if (v == 28) g_hide = 0;
        else if (v >= 30 && v < 38) g_fg = swap_rb(v - 30);
        else if (v == 39) g_fg = NONE;
        else if (v >= 40 && v < 48) g_bg = swap_rb(v - 40);
        else if (v == 49) g_bg = NONE;
        else if (v >= 90 && v < 98) g_fg = swap_rb(v - 90) | 8;
        else if (v >= 100 && v < 108) g_bg = swap_rb(v - 100) | 8;
        else if (v == 38 || v == 48) {
            if (i + 2 < n && p[i + 1] == 5) { *to = from_256(clamp(p[i + 2], 0, 255)); i += 2; }
            else if (i + 4 < n && p[i + 1] == 2) { *to = RGB_BIT | clamp(p[i + 2], 0, 255) << 16 | clamp(p[i + 3], 0, 255) << 8 | clamp(p[i + 4], 0, 255); i += 4; }
            else return;
        }
    }
}

static void code(scr *s, WCHAR end)                               /* CSI ... end; the text between is in g_buf */
{
    int p[32], n = 0, i, a, lead = 0, mid = 0;
    p[0] = -1;
    for (i = 0; i < g_n; i++) {
        WCHAR c = g_buf[i];
        if (c >= '0' && c <= '9') { if (p[n] < 0) p[n] = 0; if (p[n] < 100000) p[n] = p[n] * 10 + c - '0'; }
        else if (c == ';' || c == ':') { if (n < 31) p[++n] = -1; }
        else if (c >= '<' && c <= '?') lead = c;
        else mid = c;
    }
    n++;
    a = p[0] < 1 ? 1 : p[0];                                      /* most count from one */
    if (mid == '!' && end == 'p') { colours(NULL, 0); g_fg = g_bg = NONE; g_bold = g_rev = g_hide = g_under = 0; g_top = -1; s->a = attr(); show_cursor(s->h, TRUE); return; }
    if (mid) return;
    if (lead == '?') {
        if (end != 'h' && end != 'l') return;
        for (i = 0; i < n; i++) switch (p[i]) {
        case 7: g_nowrap = end == 'l'; break;
        case 25: show_cursor(s->h, end == 'h'); break;
        case 47: case 1047: case 1049: g_wrap = FALSE; other_screen(s, end == 'h'); break;
        }
        return;
    }
    if (lead) return;
    if (end != 'm' && end != 'n' && end != 'c' && end != 'h' && end != 'l') g_wrap = FALSE;
    switch (end) {
    case 'A': s->y = clamp(s->y - a, s->y >= top(s) ? top(s) : 0, s->rows - 1); break;
    case 'B': case 'e': s->y = clamp(s->y + a, 0, s->y <= bot(s) ? bot(s) : s->rows - 1); break;
    case 'C': case 'a': s->x = clamp(s->x + a, 0, s->w - 1); break;
    case 'D': s->x = clamp(s->x - a, 0, s->w - 1); break;
    case 'E': s->x = 0; s->y = clamp(s->y + a, 0, s->rows - 1); break;
    case 'F': s->x = 0; s->y = clamp(s->y - a, 0, s->rows - 1); break;
    case 'G': case '`': s->x = clamp(a - 1, 0, s->w - 1); break;
    case 'd': s->y = clamp(a - 1, 0, s->rows - 1); break;
    case 'H': case 'f': s->y = clamp(a - 1, 0, s->rows - 1); s->x = clamp(n > 1 ? p[1] - 1 : 0, 0, s->w - 1); break;
    case 'J':
        a = p[0] < 0 ? 0 : p[0];
        if (a == 0) { fill(s, s->x, s->y, s->w - s->x); for (i = s->y + 1; i < s->rows; i++) fill(s, 0, i, s->w); }
        else if (a == 1) { for (i = 0; i < s->y; i++) fill(s, 0, i, s->w); fill(s, 0, s->y, s->x + 1); }
        else if (a == 2) for (i = 0; i < s->rows; i++) fill(s, 0, i, s->w);
        break;
    case 'K':
        a = p[0] < 0 ? 0 : p[0];
        if (a == 0) fill(s, s->x, s->y, s->w - s->x);
        else if (a == 1) fill(s, 0, s->y, s->x + 1);
        else if (a == 2) fill(s, 0, s->y, s->w);
        break;
    case 'X': fill(s, s->x, s->y, clamp(a, 0, s->w - s->x)); break;
    case '@': push(s, a); break;
    case 'P': push(s, -a); break;
    case 'L': if (s->y >= top(s) && s->y <= bot(s)) roll(s, s->y, bot(s), -a); break;
    case 'M': if (s->y >= top(s) && s->y <= bot(s)) roll(s, s->y, bot(s), a); break;
    case 'S': roll(s, top(s), bot(s), a); break;
    case 'T': roll(s, top(s), bot(s), -a); break;
    case 'm': colours(p, n); s->a = attr(); break;
    case 'r':
        i = n > 1 && p[1] > 0 ? p[1] - 1 : s->rows - 1;
        if (p[0] <= 1 && i >= s->rows - 1) g_top = -1;
        else if (a - 1 < i && i < s->rows) { g_top = a - 1; g_bot = i; }
        s->x = s->y = 0;
        break;
    case 's': g_saved.X = (SHORT)s->x; g_saved.Y = (SHORT)s->y; break;
    case 'u': s->x = clamp(g_saved.X, 0, s->w - 1); s->y = clamp(g_saved.Y, 0, s->rows - 1); break;
    case 'n':
        if (p[0] == 5) answer(L"\x1b[0n");
        else if (p[0] == 6) { WCHAR t[32]; wsprintfW(t, L"\x1b[%d;%dR", s->y + 1, s->x + 1); answer(t); }
        break;
    case 'c': if (p[0] <= 0) answer(L"\x1b[?1;0c"); break;      /* what Windows 10's says of itself */
    case 't': if (p[0] == 18) { WCHAR t[32]; wsprintfW(t, L"\x1b[8;%d;%dt", s->rows, s->w); answer(t); } break;
    }
}

static void string_done(void)                                    /* OSC 0 and 2: the window's title */
{
    g_buf[g_n] = 0;
    if (g_osc && g_n >= 2 && (g_buf[0] == '0' || g_buf[0] == '2') && g_buf[1] == ';') SetConsoleTitleW(g_buf + 2);
    g_n = 0;
}

static void simple(scr *s, WCHAR c)                              /* ESC c */
{
    g_st = TEXT;
    switch (c) {
    case '[': g_st = CSI; g_n = 0; break;
    case ']': case 'P': case '_': case '^': case 'X': g_st = STR; g_n = 0; g_osc = c == ']'; break;
    case '(': case ')': case '*': case '+': case '#': case '%': case ' ': g_st = ESC_SKIP; break;
    case '7': g_saved.X = (SHORT)s->x; g_saved.Y = (SHORT)s->y; break;
    case '8': g_wrap = FALSE; s->x = clamp(g_saved.X, 0, s->w - 1); s->y = clamp(g_saved.Y, 0, s->rows - 1); break;
    case 'D': down(s); break;
    case 'E': s->x = 0; down(s); break;
    case 'M': if (s->y == top(s)) roll(s, top(s), bot(s), -1); else if (s->y > 0) s->y--; break;
    case 'c':
        g_fg = g_bg = NONE; g_bold = g_rev = g_hide = g_under = 0; g_top = -1; g_wrap = FALSE; s->a = attr();
        for (s->y = 0; s->y < s->rows; s->y++) fill(s, 0, s->y, s->w);
        s->x = s->y = 0;
        break;
    }
}

static void translate(HANDLE h, const WCHAR *t, DWORD n)
{
    static WCHAR high;                                            /* the first half of a letter beyond 0xFFFF */
    WCHAR run[256];
    scr s;
    int k = 0, from = 0;
    if (!look(g_alt ? g_alt : h, &s)) return;
    if (g_wrap && (s.x != g_wrap_at.X || s.b.dwCursorPosition.Y != g_wrap_at.Y)) g_wrap = FALSE;     /* somebody moved it */
    for (; n; n--, t++) {
        WCHAR c = *t;
        if (g_st == STR || g_st == STR_ESC) {
            if (g_st == STR_ESC && c == '\\') { string_done(); g_st = TEXT; }
            else if (g_st == STR_ESC) { string_done(); simple(&s, c); }
            else if (c == 7) { string_done(); g_st = TEXT; }
            else if (c == 27) g_st = STR_ESC;
            else if (c == 0x18 || c == 0x1A) { g_n = 0; g_st = TEXT; }
            else if (g_n < 255) g_buf[g_n++] = c;
            continue;
        }
        if (c == 27) { flush(&s, run, &k, from); g_st = ESC; continue; }
        if (c < 32) {                                             /* these count inside a code too */
            flush(&s, run, &k, from);
            switch (c) {
            case 7: { DWORD d; WriteConsoleW(s.h, L"\x07", 1, &d, NULL); break; }   /* the bell, the old way */
            case 8: g_wrap = FALSE; if (s.x) s.x--; break;
            case 9: g_wrap = FALSE; s.x = clamp((s.x | 7) + 1, 0, s.w - 1); break;
            case 10: case 11: case 12: g_wrap = FALSE; if (!(g_on & VT_NO_CR)) s.x = 0; down(&s); break;
            case 13: g_wrap = FALSE; s.x = 0; break;
            case 0x18: case 0x1A: g_st = TEXT; break;
            }
            continue;
        }
        if (g_st == ESC) { simple(&s, c); continue; }
        if (g_st == ESC_SKIP) { g_st = TEXT; continue; }
        if (g_st == CSI) {
            if (c >= 0x40 && c <= 0x7E) { g_st = TEXT; code(&s, c); if (c == 'b' && g_last) { int r = 0, i; for (i = 0; i < g_n; i++) if (g_buf[i] >= '0' && g_buf[i] <= '9') r = clamp(r * 10 + g_buf[i] - '0', 0, 9999); for (r = clamp(r ? r : 1, 0, s.w - s.x), i = 0; i < r; i++) { WCHAR one = g_last; int w = 1; flush(&s, &one, &w, s.x); if (s.x < s.w - 1) s.x++; } } }
            else if (g_n < 255) g_buf[g_n++] = c;
            continue;
        }
        if (c == 127) continue;
        {
            unsigned cp = c;
            int w;
            if (c >= 0xD800 && c < 0xDC00) { high = c; continue; }
            if (c >= 0xDC00 && c < 0xE000) { if (!high) continue; cp = 0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00); high = 0; c = 0x25A1; }
            w = columns(cp);
            if (!w) continue;
            if (g_wrap && !g_nowrap) { flush(&s, run, &k, from); g_wrap = FALSE; s.x = 0; down(&s); }
            if (w == 2 && s.x == s.w - 1) { flush(&s, run, &k, from); fill(&s, s.x, s.y, 1); if (g_nowrap) continue; s.x = 0; down(&s); }
            if (!k) from = s.x;
            run[k++] = g_raster ? relative(c) : c;
            if (w == 2) run[k++] = ' ';
            g_last = c;
            s.x += w;
            if (s.x >= s.w) { flush(&s, run, &k, from); s.x = s.w - 1; g_wrap = TRUE; }
            else if (k >= 254) flush(&s, run, &k, from);
        }
    }
    flush(&s, run, &k, from);
    place(&s);
    if (g_wrap) g_wrap_at = pos(&s, s.x, s.y);
}

/* bytes, in the console's code page */
static BYTE g_lead;                                               /* the first byte of a letter of two, until the second comes */
static void translate_bytes(HANDLE h, const BYTE *p, DWORD n)
{
    WCHAR w[1024];
    int k = 0;
    UINT cp = g_cp ? g_cp : GetConsoleOutputCP();
    if (cp != CP_UTF8) {
        while (n) {
            int part = n > 1000 ? 1000 : (int)n, got;
            int at;
            if (g_lead) {                                     /* the first half came with the write before */
                char two[2];
                two[0] = (char)g_lead; two[1] = (char)*p++;
                n--;
                g_lead = 0;
                if ((got = MultiByteToWideChar(cp, 0, two, 2, w, 1024)) > 0) translate(h, w, got);
                continue;
            }
            /* (a second half can look like a first: only from the start on is it known) */
            for (at = 0; at < part; at += IsDBCSLeadByteEx(cp, p[at]) ? 2 : 1) ;
            if (at > part && (DWORD)part == n) { g_lead = p[part - 1]; n--; }
            if (at > part && !--part) continue;
            got = MultiByteToWideChar(cp, 0, (LPCSTR)p, part, w, 1024);
            if (got <= 0) return;
            translate(h, w, got);
            p += part; n -= part;
        }
        return;
    }
    while (n) {
        BYTE c = *p;
        if (!g_parts && c < 0x80) { w[k++] = c; p++; n--; }
        else if (g_parts && (c & 0xC0) != 0x80) { g_parts = 0; w[k++] = 0xFFFD; }      /* the letter was cut off */
        else if (!g_parts && (c < 0xC2 || c > 0xF4)) { w[k++] = 0xFFFD; p++; n--; }
        else {
            int need;
            g_part[g_parts++] = c; p++; n--;
            need = g_part[0] < 0xE0 ? 2 : g_part[0] < 0xF0 ? 3 : 4;
            if (g_parts == need) {
                unsigned u = need == 2 ? g_part[0] & 31 : need == 3 ? g_part[0] & 15 : g_part[0] & 7;
                int i;
                for (i = 1; i < need; i++) u = u << 6 | (g_part[i] & 63);
                g_parts = 0;
                if (u < 0x10000) w[k++] = (WCHAR)u;
                else { u -= 0x10000; w[k++] = (WCHAR)(0xD800 + (u >> 10)); w[k++] = (WCHAR)(0xDC00 + (u & 0x3FF)); }
            }
        }
        if (k > 1020) { translate(h, w, k); k = 0; }
    }
    if (k) translate(h, w, k);
}

/* ---- the functions of Windows ---------------------------------------------------------------------------- */
VX_EXPORT BOOL WINAPI vx_WriteConsoleW(HANDLE h, const void *p, DWORD n, DWORD *did, void *no);
VX_EXPORT BOOL WINAPI vx_WriteConsoleA(HANDLE h, const void *p, DWORD n, DWORD *did, void *no);
VX_EXPORT BOOL WINAPI vx_WriteFile(HANDLE h, const void *p, DWORD n, DWORD *did, OVERLAPPED *o);

static BOOL is_screen(HANDLE h)
{
    CONSOLE_SCREEN_BUFFER_INFO b;
#if VX_OS < 602
    if (h == (HANDLE)(LONG_PTR)STD_OUTPUT_HANDLE || h == (HANDLE)(LONG_PTR)STD_ERROR_HANDLE) h = GetStdHandle((DWORD)(LONG_PTR)h);    /* (it may be a file) */
    if (((ULONG_PTR)h & 3) != 3) return FALSE;                    /* a console's handles, before Windows 8 */
#endif
    return GetConsoleScreenBufferInfo(h, &b);
}

/* ucrtbase.dll and msvcrt.dll are Windows' own and call Windows' own WriteFile: what the program prints with
 * printf must be translated as well. Only the pointers they call through are changed, in this process. */
static void runtimes(void)
{
    static const WCHAR *const dll[] = { L"ucrtbase.dll", L"msvcrt.dll" };
    static const char *const name[] = { "WriteFile", "WriteConsoleW", "WriteConsoleA" };
    void *mine[3];
    int i, j, k;
    mine[0] = (void *)vx_WriteFile; mine[1] = (void *)vx_WriteConsoleW; mine[2] = (void *)vx_WriteConsoleA;
    for (i = 0; i < 2; i++) {
        BYTE *m = (BYTE *)GetModuleHandleW(dll[i]);
        IMAGE_NT_HEADERS *nt;
        IMAGE_IMPORT_DESCRIPTOR *d;
        if (!m) continue;
        nt = (IMAGE_NT_HEADERS *)(m + ((IMAGE_DOS_HEADER *)m)->e_lfanew);
        if (!nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress) continue;
        for (d = (IMAGE_IMPORT_DESCRIPTOR *)(m + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress); d->FirstThunk; d++) {
            void **t = (void **)(m + d->FirstThunk);
            for (; *t; t++) for (j = 0; j < 3; j++) for (k = 0; k < 2; k++) {
                HMODULE from = GetModuleHandleW(k ? L"kernelbase.dll" : L"kernel32.dll");
                DWORD old;
                if (!from || *t != (void *)GetProcAddress(from, name[j])) continue;
                if (VirtualProtect(t, sizeof(*t), PAGE_READWRITE, &old)) { *t = mine[j]; VirtualProtect(t, sizeof(*t), old, &old); }
                break;
            }
        }
    }
}

/* With the bitmap font (the one Vista and 7 start with) and UTF-8 as its code page, the console keeps nothing
 * but plain letters: a line drawn as U+2500 is read back as an arrow (measured on Vista, 2026-12-25). What is
 * translated here goes in as UTF-16 anyway, so the console keeps the PC's own code page meanwhile. */
static BOOL held;
static void real_cp(BOOL on)
{
    if (on) {
        CONSOLE_FONT_INFOEX f;
        HANDLE h = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        vx_memset(&f, 0, sizeof(f)); f.cbSize = sizeof(f);
        g_raster = h != INVALID_HANDLE_VALUE && GetCurrentConsoleFontEx(h, FALSE, &f) && !(f.FontFamily & TMPF_TRUETYPE);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (GetConsoleOutputCP() == CP_UTF8) { g_cp = CP_UTF8; held = SetConsoleOutputCP(GetOEMCP()); }
    } else if (held || g_cp) {
        if (g_cp) SetConsoleOutputCP(g_cp);
        held = FALSE;
    }
}

/* the process ends: the window's code page is the next program's (no lock: the other threads are gone) */
void vt_end(void) { if (held) real_cp(FALSE); }

VX_EXPORT BOOL WINAPI vx_SetConsoleOutputCP(UINT cp)
{
    BOOL r;
    if (g_on && cp == CP_UTF8) { g_cp = cp; return TRUE; }
    r = SetConsoleOutputCP(cp);
    if (cp == CP_UTF8) g_cp = cp;                                  /* (also if this console refuses it: the program means UTF-8) */
    else if (r) g_cp = 0;
    return r;
}
VX_EXPORT UINT WINAPI vx_GetConsoleOutputCP(void) { return g_on && g_cp ? g_cp : GetConsoleOutputCP(); }

VX_EXPORT BOOL WINAPI vx_SetConsoleMode(HANDLE h, DWORD m)
{
    CONSOLE_SCREEN_BUFFER_INFO b;
    DWORD e;
    if (SetConsoleMode(h, m)) {
        if (g_on && is_screen(h)) { lock(); g_on = 0; g_st = TEXT; g_parts = 0; g_lead = 0; real_cp(FALSE); unlock(); }        /* (a mode without the flag, or this Windows knows it) */
        return TRUE;
    }
    e = GetLastError();
    if (!(m & (VT_ON | VT_NO_CR)) || !GetConsoleScreenBufferInfo(h, &b)) { SetLastError(e); return FALSE; }
    if (!SetConsoleMode(h, m & ~(DWORD)(VT_ON | VT_NO_CR))) return FALSE;
    lock();
    if (!g_on && !g_alt) g_plain = b.wAttributes & 0xFF;
    if (!g_on && m & VT_ON) real_cp(TRUE);
    g_on = m & VT_ON ? (LONG)(m & (VT_ON | VT_NO_CR)) : 0;
    if (g_on) { VX_TRACE("SetConsoleMode: screen codes, translated here"); runtimes(); }
    unlock();
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetConsoleMode(HANDLE h, DWORD *m)
{
    if (!GetConsoleMode(h, m)) return FALSE;
    if (g_on && is_screen(h)) *m |= g_on;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetConsoleScreenBufferInfo(HANDLE h, CONSOLE_SCREEN_BUFFER_INFO *b)
{
    BOOL r = GetConsoleScreenBufferInfo(h, b);
    if (r && g_alt) {
        lock();
        if (g_alt) r = GetConsoleScreenBufferInfo(g_alt, b);
        unlock();
    }
    return r;
}

VX_EXPORT BOOL WINAPI vx_WriteConsoleW(HANDLE h, const void *p, DWORD n, DWORD *did, void *no)
{
    if (!g_on || !p || !is_screen(h)) return WriteConsoleW(h, p, n, did, no);
    lock(); translate(h, p, n); unlock();
    if (did) *did = n;
    return TRUE;
}
VX_EXPORT BOOL WINAPI vx_WriteConsoleA(HANDLE h, const void *p, DWORD n, DWORD *did, void *no)
{
    if (!g_on || !p || !is_screen(h)) return WriteConsoleA(h, p, n, did, no);
    lock(); translate_bytes(h, p, n); unlock();
    if (did) *did = n;
    return TRUE;
}
VX_EXPORT BOOL WINAPI vx_WriteFile(HANDLE h, const void *p, DWORD n, DWORD *did, OVERLAPPED *o)
{
    if (!g_on || !p || !is_screen(h)) return WriteFile(h, p, n, did, o);
    lock(); translate_bytes(h, p, n); unlock();
    if (did) *did = n;
    return TRUE;
}
