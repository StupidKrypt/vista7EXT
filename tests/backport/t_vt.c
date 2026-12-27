/* t_vt.c - Windows 10's screen codes (ENABLE_VIRTUAL_TERMINAL_PROCESSING) on a console that knows none.
 * What the codes do: Microsoft Learn, "Console Virtual Terminal Sequences". A console without them says
 * "absent" (SetConsoleMode refuses 4); the checks run in a screen buffer of their own, 80 x 25. */
#include "bp.h"

static HANDLE g_out;
static BOOL (WINAPI *g_write)(HANDLE, const void *, DWORD, DWORD *, void *);

static void put(const WCHAR *s) { DWORD n = 0; OK(g_write(g_out, s, lstrlenW(s), &n, NULL)); EQ(n, (DWORD)lstrlenW(s)); }
static WCHAR at(int x, int y) { WCHAR c = 0; DWORD n; COORD p = { (SHORT)x, (SHORT)y }; ReadConsoleOutputCharacterW(g_out, &c, 1, p, &n); return c; }
static WORD col(int x, int y) { WORD a = 0; DWORD n; COORD p = { (SHORT)x, (SHORT)y }; ReadConsoleOutputAttribute(g_out, &a, 1, p, &n); return a & 0xFF; }
static int cur(void) { CONSOLE_SCREEN_BUFFER_INFO b; GetConsoleScreenBufferInfo(g_out, &b); return b.dwCursorPosition.Y * 1000 + b.dwCursorPosition.X; }

void t_vt(void)
{
    FN(k32, SetConsoleMode, BOOL, (HANDLE, DWORD));
    FN(k32, GetConsoleMode, BOOL, (HANDLE, DWORD *));
    FN(k32, WriteConsoleW, BOOL, (HANDLE, const void *, DWORD, DWORD *, void *));
    FN(k32, WriteFile, BOOL, (HANDLE, const void *, DWORD, DWORD *, OVERLAPPED *));
    FN(k32, SetConsoleOutputCP, BOOL, (UINT));
    FN(k32, GetConsoleOutputCP, UINT, (void));
    FN(k32, GetConsoleScreenBufferInfo, BOOL, (HANDLE, CONSOLE_SCREEN_BUFFER_INFO *));
    HANDLE was, in;
    SMALL_RECT r = { 0, 0, 0, 0 };
    COORD size = { 80, 25 };
    DWORD m = 0, n, cp;
    CONSOLE_SCREEN_BUFFER_INFO b;
    CONSOLE_CURSOR_INFO ci;
    WCHAR title[64];
    int i;

    AllocConsole();
    was = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_EXISTING, 0, NULL);
    g_out = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE, 3, NULL, CONSOLE_TEXTMODE_BUFFER, NULL);
    if (g_out == INVALID_HANDLE_VALUE) { INFO(L"  (no console here)\r\n"); return; }
    SetConsoleWindowInfo(g_out, TRUE, &r);
    SetConsoleScreenBufferSize(g_out, size);
    r.Right = 79; r.Bottom = 24;
    SetConsoleWindowInfo(g_out, TRUE, &r);
    SetConsoleActiveScreenBuffer(g_out);
    GetConsoleScreenBufferInfo(g_out, &b);
    if (b.srWindow.Bottom - b.srWindow.Top != 24) { INFO(L"  (the window cannot be 25 lines high)\r\n"); goto out; }
    g_write = pWriteConsoleW;

    if (!pSetConsoleMode(g_out, 7)) { if (bp_vx) OK(!"the mode is taken"); else bp_absent++; goto out; }
    OK(pGetConsoleMode(g_out, &m)); EQ(m, 7);
    /* text, places, colours */
    put(L"\x1b[2J\x1b[H\x1b[31mAB\x1b[0mC");
    EQ(at(0, 0), 'A'); EQ(at(2, 0), 'C'); EQ(col(0, 0), 4); EQ(col(2, 0), 7); EQ(cur(), 3);
    put(L"\x1b[5;10HX"); EQ(at(9, 4), 'X'); EQ(cur(), 4010);
    put(L"\x1b[2A\x1b[3D"); EQ(cur(), 2007);
    put(L"\x1b[B\x1b[2C\x1b[1G"); EQ(cur(), 3000);
    put(L"\x1b[92;44mg\x1b[7mi\x1b[m"); EQ(col(0, 3), 0x1A); EQ(col(1, 3), 0xA1);
    put(L"\x1b[38;2;255;255;255;48;2;8;8;8mw\x1b[38;5;196mr\x1b[48;5;21mb\x1b[m");
    EQ(col(2, 3), 0x0F); EQ(col(3, 3), 0x0C); EQ(col(4, 3), 0x9C);
    /* a code in two pieces, and one nobody knows */
    put(L"\x1b[7;"); put(L"1Hq"); EQ(at(0, 6), 'q');
    put(L"\x1b[?2026h\x1b]66;w=1; \x1b\\\x1bP+q4d73\x1b\\\x1b[>0q\x1b_Gi=1;AAAA\x1b\\z"); EQ(at(1, 6), 'z'); EQ(cur(), 6002);
    put(L"\x1b]2;vx title\x07"); GetConsoleTitleW(title, 64); OK(!lstrcmpW(title, L"vx title"));
    /* wiping */
    put(L"\x1b[10;1Habcdef\x1b[10;3H\x1b[K"); EQ(at(1, 9), 'b'); EQ(at(2, 9), ' '); EQ(at(5, 9), ' ');
    put(L"\x1b[10;1Habcdef\x1b[10;3H\x1b[1K"); EQ(at(2, 9), ' '); EQ(at(3, 9), 'd');
    put(L"\x1b[10;1Habcdef\x1b[10;2H\x1b[2P"); EQ(at(1, 9), 'd'); EQ(at(3, 9), 'f'); EQ(at(4, 9), ' ');
    put(L"\x1b[10;2H\x1b[@"); EQ(at(1, 9), ' '); EQ(at(2, 9), 'd');
    put(L"\x1b[10;1Habcdef\x1b[10;2H\x1b[2X"); EQ(at(0, 9), 'a'); EQ(at(1, 9), ' '); EQ(at(2, 9), ' '); EQ(at(3, 9), 'd'); EQ(cur(), 9001);
    /* the last column: the next letter goes to the next line, not before */
    put(L"\x1b[12;80HL"); EQ(cur(), 11079); put(L"M"); EQ(at(79, 11), 'L'); EQ(at(0, 12), 'M');
    /* a part that scrolls */
    put(L"\x1b[2J\x1b[1;1Htop\x1b[3;1Hthree\x1b[4;1Hfour\x1b[3;4r\x1b[4;1H\nnew\x1b[r");
    EQ(at(0, 0), 't'); EQ(at(0, 2), 'f'); EQ(at(0, 3), 'n');
    put(L"\x1b[2J\x1b[1;1Ha\r\nb\r\nc\x1b[2;1H\x1b[L"); EQ(at(0, 0), 'a'); EQ(at(0, 1), ' '); EQ(at(0, 2), 'b'); EQ(at(0, 3), 'c');
    put(L"\x1b[M"); EQ(at(0, 1), 'b'); EQ(at(0, 2), 'c');
    put(L"\x1b[S"); EQ(at(0, 0), 'b'); put(L"\x1b[T"); EQ(at(0, 0), ' '); EQ(at(0, 1), 'b');
    put(L"\x1b[25;1Hlast\r\n"); EQ(at(0, 23), 'l'); EQ(cur(), 24000);
    /* keep and take back the place; the cursor hidden */
    put(L"\x1b[6;6H\x1b""7\x1b[1;1H\x1b""8"); EQ(cur(), 5005);
    put(L"\x1b[?25l"); GetConsoleCursorInfo(g_out, &ci); EQ(ci.bVisible, FALSE);
    put(L"\x1b[?25h"); GetConsoleCursorInfo(g_out, &ci); EQ(ci.bVisible, TRUE);
    /* bytes in UTF-8, a letter in two pieces */
    cp = pGetConsoleOutputCP();
    OK(pSetConsoleOutputCP(65001)); EQ(pGetConsoleOutputCP(), 65001);
    OK(pWriteFile(g_out, "\x1b[8;1H\xe2\x94", 8, &n, NULL)); EQ(n, 8);
    OK(pWriteFile(g_out, "\x80\xc3\xa9\xe2\x96\x80", 6, &n, NULL)); EQ(n, 6);
    OK(pSetConsoleOutputCP(cp)); EQ(pGetConsoleOutputCP(), cp);
    EQ(at(0, 7), 0x2500); EQ(at(1, 7), 0xE9); EQ(at(2, 7), 0x2580);
    /* the same, asked for before the codes were switched on */
    OK(pSetConsoleMode(g_out, 3)); OK(pSetConsoleOutputCP(65001)); OK(pSetConsoleMode(g_out, 7)); EQ(pGetConsoleOutputCP(), 65001);
    OK(pWriteFile(g_out, "\x1b[8;1H\xe2\x96\x84\xe2\x94\x83", 12, &n, NULL)); EQ(n, 12);
    OK(pSetConsoleOutputCP(cp));
    EQ(at(0, 7), 0x2584); OK(at(1, 7) == 0x2503 || at(1, 7) == 0x2502);       /* the thick line, or the thin one where the font has no other */
    /* "where is the cursor?" is answered as typed keys */
    in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_EXISTING, 0, NULL);
    FlushConsoleInputBuffer(in);
    put(L"\x1b[4;9H\x1b[6n");
    {
        INPUT_RECORD ir[32]; WCHAR got[32]; int k = 0;
        n = 0; Sleep(100); PeekConsoleInputW(in, ir, 32, &n);
        for (i = 0; i < (int)n; i++) if (ir[i].EventType == KEY_EVENT && ir[i].Event.KeyEvent.bKeyDown && k < 31) got[k++] = ir[i].Event.KeyEvent.uChar.UnicodeChar;
        got[k] = 0;
        OK(!lstrcmpW(got, L"\x1b[4;9R"));
        FlushConsoleInputBuffer(in);
    }
    CloseHandle(in);
    /* the other screen, and back: what was there is there again */
    put(L"\x1b[2J\x1b[1;1Hmain\x1b[?1049h\x1b[2J\x1b[1;1Halt");
    OK(pGetConsoleScreenBufferInfo(g_out, &b)); EQ(b.srWindow.Right - b.srWindow.Left, 79); EQ(b.srWindow.Bottom - b.srWindow.Top, 24);
    put(L"\x1b[?1049l"); EQ(at(0, 0), 'm'); EQ(at(3, 0), 'n'); EQ(cur(), 4);
    /* a letter of two bytes in two writes (Shift-JIS), and one whose second byte looks like a first */
    cp = pGetConsoleOutputCP();
    if (pSetConsoleOutputCP(932)) {
        FN(k32, WriteConsoleA, BOOL, (HANDLE, const void *, DWORD, DWORD *, void *));
        put(L"\x1b[2J\x1b[1;1H");
        OK(pWriteConsoleA(g_out, "a\x82", 2, &n, NULL)); EQ(n, 2); EQ(cur(), 1);
        OK(pWriteConsoleA(g_out, "\xA0", 1, &n, NULL)); EQ(cur(), 3);
        OK(pWriteConsoleA(g_out, "\x82\x9F", 2, &n, NULL)); EQ(cur(), 5);
        pSetConsoleOutputCP(cp);
    }
    /* switched off: the codes are text again, a file is a file */
    OK(pSetConsoleMode(g_out, 3)); OK(pGetConsoleMode(g_out, &m)); EQ(m, 3);
    put(L"\r\x1b[31mZ"); EQ(at(1, 0), '[');
    {
        WCHAR f[MAX_PATH]; char back[8] = { 0 }; HANDLE h;
        OK(pSetConsoleMode(g_out, 7));
        lstrcpyW(f, bp_tmp); lstrcatW(f, L"vt.txt");
        h = CreateFileW(f, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
        OK(pWriteFile(h, "\x1b[31m", 5, &n, NULL)); EQ(n, 5);
        SetFilePointer(h, 0, NULL, FILE_BEGIN); ReadFile(h, back, 7, &n, NULL); EQ(n, 5); OK(back[0] == 0x1b && back[4] == 'm');
        {   /* "standard output" by its number, while that is a file */
            HANDLE std = GetStdHandle(STD_OUTPUT_HANDLE);
            SetFilePointer(h, 0, NULL, FILE_BEGIN); SetEndOfFile(h);
            SetStdHandle(STD_OUTPUT_HANDLE, h);
            if (WriteFile((HANDLE)(LONG_PTR)-11, "a", 1, &n, NULL)) {      /* (Windows 8 and later take no such handle) */
                OK(pWriteFile((HANDLE)(LONG_PTR)-11, "bc", 2, &n, NULL)); EQ(n, 2);
                EQ(GetFileSize(h, NULL), 3);
            }
            SetStdHandle(STD_OUTPUT_HANDLE, std);
        }
        CloseHandle(h);
        pSetConsoleMode(g_out, 3);
    }
    FAILS(pSetConsoleMode(g_out, 0x8000 | 7), ERROR_INVALID_PARAMETER);
out:
    if (was != INVALID_HANDLE_VALUE) { SetConsoleActiveScreenBuffer(was); CloseHandle(was); }
    CloseHandle(g_out);
}
