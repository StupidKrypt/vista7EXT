/* t_wex.c - winhttp's WinHttpAddRequestHeadersEx, WinHttpQueryHeadersEx, WinHttpReadDataEx,
 * against a server of a few lines in this program (127.0.0.1, any port). */
#include <winsock2.h>
#include "bp.h"
#include <winhttp.h>
#define WH L"winhttp.dll"
typedef struct { const void *name, *value; } ext;
static char g_req[4096];
static SOCKET g_l;

static DWORD WINAPI serve(LPVOID x)
{
    static const char head[] = "HTTP/1.1 200 Fine\r\nSet-Cookie: a=1\r\nContent-Length: 10\r\nX-Two:   zwei  \r\nSet-Cookie: b=2\r\nX-Empty:\r\n\r\n12345";
    SOCKET s = accept(g_l, NULL, NULL);
    int n = 0, k;
    while (n < 4000 && (k = recv(s, g_req + n, 4000 - n, 0)) > 0) { n += k; g_req[n] = 0; if (n > 4 && !vx_strcmp(g_req + n - 4, "\r\n\r\n")) break; }
    send(s, head, sizeof(head) - 1, 0);
    Sleep(1500);
    send(s, "67890", 5, 0);
    shutdown(s, SD_SEND);
    recv(s, g_req + 4090, 1, 0);
    closesocket(s);
    return 0;
}
static BOOL sent(const char *line)
{
    int i, n = lstrlenA(line), k;
    for (i = 0; g_req[i]; i++) { for (k = 0; k < n && g_req[i + k] == line[k]; k++) ; if (k == n) return TRUE; }
    return FALSE;
}

void t_wex(void)
{
    FN(WH, WinHttpAddRequestHeadersEx, DWORD, (HINTERNET, DWORD, ULONGLONG, ULONGLONG, DWORD, ext *));
    FN(WH, WinHttpQueryHeadersEx, DWORD, (HINTERNET, DWORD, ULONGLONG, UINT, DWORD *, const void *const *, void *, DWORD *, ext **, DWORD *));
    FN(WH, WinHttpReadDataEx, DWORD, (HINTERNET, void *, DWORD, DWORD *, ULONGLONG, DWORD, void *));
    FN(WH, WinHttpOpen, HINTERNET, (LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD));
    FN(WH, WinHttpConnect, HINTERNET, (HINTERNET, LPCWSTR, INTERNET_PORT, DWORD));
    FN(WH, WinHttpOpenRequest, HINTERNET, (HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD));
    FN(WH, WinHttpSendRequest, BOOL, (HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR));
    FN(WH, WinHttpReceiveResponse, BOOL, (HINTERNET, LPVOID));
    FN(WH, WinHttpCloseHandle, BOOL, (HINTERNET));
    WSADATA wsa;
    struct sockaddr_in a = { 0 };
    int n = sizeof(a);
    HINTERNET s, c, r;
    HANDLE t;
    ext h[3], *list = NULL;
    static BYTE buf[2000];
    char data[20];
    DWORD len, count, i, got, t0;
    const void *name;
    if (!pWinHttpAddRequestHeadersEx || !pWinHttpQueryHeadersEx || !pWinHttpReadDataEx) return;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    g_l = socket(AF_INET, SOCK_STREAM, 0);
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    OK(!bind(g_l, (struct sockaddr *)&a, sizeof(a)) && !listen(g_l, 1) && !getsockname(g_l, (struct sockaddr *)&a, &n));
    t = CreateThread(NULL, 0, serve, NULL, 0, NULL);
    s = pWinHttpOpen(L"bptest", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    c = pWinHttpConnect(s, L"127.0.0.1", ntohs(a.sin_port), 0);
    r = pWinHttpOpenRequest(c, L"GET", L"/x", NULL, NULL, NULL, 0);
    OK(r != NULL);
    h[0].name = L"X-One"; h[0].value = L"eins: \"1\""; h[1].name = L"X-Gone"; h[1].value = L"weg";
    EQ(pWinHttpAddRequestHeadersEx(r, WINHTTP_ADDREQ_FLAG_ADD, 1, 0, 2, h), 0);
    h[0].name = "X-Three"; h[0].value = "drei";
    EQ(pWinHttpAddRequestHeadersEx(r, WINHTTP_ADDREQ_FLAG_ADD, 0, 0, 1, h), 0);
    h[0].name = L"X-Gone"; h[0].value = L"";
    EQ(pWinHttpAddRequestHeadersEx(r, WINHTTP_ADDREQ_FLAG_REPLACE, 1, 0, 1, h), 0);
    h[0].name = L"X-Bad"; h[0].value = L"a\r\nX-Smuggled: b";
    OK(pWinHttpAddRequestHeadersEx(r, WINHTTP_ADDREQ_FLAG_ADD, 1, 0, 1, h) != 0);
    h[0].value = L"a\rb"; OK(pWinHttpAddRequestHeadersEx(r, WINHTTP_ADDREQ_FLAG_ADD, 1, 0, 1, h) != 0); h[0].value = L"a\nb"; OK(pWinHttpAddRequestHeadersEx(r, WINHTTP_ADDREQ_FLAG_ADD, 1, 0, 1, h) != 0);
    EQ(pWinHttpAddRequestHeadersEx(r, WINHTTP_ADDREQ_FLAG_ADD, 1, 0, 0, h), ERROR_INVALID_PARAMETER);
    len = 0; count = 9;
    OK(pWinHttpQueryHeadersEx(r, 21, 0, 0, NULL, NULL, NULL, &len, &list, &count) == ERROR_WINHTTP_INCORRECT_HANDLE_STATE);
    OK(pWinHttpSendRequest(r, NULL, 0, NULL, 0, 0, 0) && pWinHttpReceiveResponse(r, NULL));
    OK(sent("\r\nX-One: eins: \"1\"\r\n")); OK(sent("\r\nX-Three: drei\r\n")); OK(!sent("X-Gone")); OK(!sent("X-Smuggled"));
    /* all of them */
    len = 0;
    EQ(pWinHttpQueryHeadersEx(r, 21, 0, 0, NULL, NULL, NULL, &len, &list, &count), ERROR_INSUFFICIENT_BUFFER);
    OK(len > 5 * sizeof(ext) && len < sizeof(buf));
    i = len; buf[i] = 0xCC; len--;
    EQ(pWinHttpQueryHeadersEx(r, 21, 0, 0, NULL, NULL, buf, &len, &list, &count), ERROR_INSUFFICIENT_BUFFER); EQ(len, i);
    EQ(pWinHttpQueryHeadersEx(r, 21, 0, 0, NULL, NULL, buf, &len, &list, &count), 0);
    EQ(count, 5); EQ(buf[i], 0xCC);
    if (count == 5) {
        /* (each once; Windows' own winhttp does not always keep their order, Wine's does) */
        static const WCHAR *const all[5][2] = { { L"Set-Cookie", L"a=1" }, { L"Content-Length", L"10" }, { L"X-Two", L"zwei" }, { L"Set-Cookie", L"b=2" }, { L"X-Empty", L"" } };
        unsigned a, b, c;
        for (a = 0; a < 5; a++) { for (b = c = 0; b < 5; b++) if (!lstrcmpW(list[b].name, all[a][0]) && !lstrcmpW(list[b].value, all[a][1])) c++; EQ(c, 1); }
        for (b = 0; b < 5; b++) INFO(L"  %s: %s\r\n", list[b].name, list[b].value);
    }
    /* one by one, by number, as sent */
    i = 0; len = sizeof(buf); list = NULL;
    EQ(pWinHttpQueryHeadersEx(r, WINHTTP_QUERY_SET_COOKIE | 0x01000000, 0, 0, &i, NULL, buf, &len, &list, &count), 0);
    EQ(count, 1); EQ(i, 1); OK(list && !lstrcmpA(list[0].name, "Set-Cookie") && !lstrcmpA(list[0].value, "a=1"));
    len = sizeof(buf);
    EQ(pWinHttpQueryHeadersEx(r, WINHTTP_QUERY_SET_COOKIE, 0, 0, &i, NULL, buf, &len, &list, &count), 0); EQ(i, 2); OK(!lstrcmpW(list[0].value, L"b=2"));
    len = sizeof(buf);
    EQ(pWinHttpQueryHeadersEx(r, WINHTTP_QUERY_SET_COOKIE, 0, 0, &i, NULL, buf, &len, &list, &count), ERROR_WINHTTP_HEADER_NOT_FOUND);
    /* by name */
    name = L"x-two"; len = sizeof(buf);
    EQ(pWinHttpQueryHeadersEx(r, WINHTTP_QUERY_CUSTOM, 0, 0, NULL, &name, buf, &len, &list, &count), 0); OK(count == 1 && !lstrcmpW(list[0].value, L"zwei"));
    name = L"X-Three"; len = sizeof(buf);
    EQ(pWinHttpQueryHeadersEx(r, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_REQUEST_HEADERS, 0, 0, NULL, &name, buf, &len, &list, &count), 0); OK(count == 1 && !lstrcmpW(list[0].value, L"drei"));
    EQ(pWinHttpQueryHeadersEx(r, WINHTTP_QUERY_STATUS_CODE, 0, 0, NULL, NULL, buf, &len, &list, &count), ERROR_INVALID_PARAMETER);
    EQ(pWinHttpQueryHeadersEx(r, WINHTTP_QUERY_RAW_HEADERS_CRLF, 0, 0, NULL, NULL, buf, &len, &list, &count), ERROR_INVALID_PARAMETER);
    /* what is there, at once; then, with the flag, all that is asked for */
    t0 = GetTickCount();
    EQ(pWinHttpReadDataEx(r, data, 3, &got, 0, 0, NULL), 0); OK(got == 3 && data[0] == '1');
    EQ(pWinHttpReadDataEx(r, data, 20, &got, 0, 0, NULL), 0); OK(got == 2 && data[0] == '4');
    OK(GetTickCount() - t0 < 1000);
    EQ(pWinHttpReadDataEx(r, data, 20, &got, 1, 0, NULL), 0); OK(got == 5 && data[4] == '0');
    EQ(pWinHttpReadDataEx(r, data, 20, &got, 0, 0, NULL), 0); EQ(got, 0);
    EQ(pWinHttpReadDataEx(r, data, 20, &got, 0, 1, data), ERROR_INVALID_PARAMETER);
    pWinHttpCloseHandle(r); pWinHttpCloseHandle(c); pWinHttpCloseHandle(s);
    closesocket(g_l);
    WaitForSingleObject(t, 3000);
}
