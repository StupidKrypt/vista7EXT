static void put(const char *s, int n) { static char buf[65536]; static int u; DWORD w; if (!s || u + n > 65000) { WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buf, u, &w, 0); u = 0; } if (s) { memcpy(buf + u, s, n); u += n; } }
static void putw(const WCHAR *s) { char c[3]; for (; *s; s++) { c[0] = *s < 128 ? (char)*s : '?'; put(c, 1); } }
static void hexn(ULONG v) { char c[8]; int i; for (i = 0; i < 8; i++) c[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15]; put(c, 8); }
static void emit(const char *fn, ULONG extra, const WCHAR *a, const WCHAR *b, HRESULT hr, const WCHAR *res, LONG num)
{ /* fn|extra|a|b|hr|result|number */
  put(fn, lstrlenA(fn)); put("|", 1); hexn(extra); put("|", 1); putw(a); put("|", 1); putw(b ? b : L"-"); put("|", 1); hexn(hr); put("|", 1); putw(res); put("|", 1); hexn(num); put("\n", 1); }
