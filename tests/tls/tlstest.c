/* src/secvx/tls.c against a server made of BearSSL's other half, in the same process: what happens when the server has
 * closed, when what answers is not TLS, and which cipher is asked for first. */
static unsigned long g_now = 1000000;
#include "../../src/secvx/secvx_int.h"
#define GetTickCount() g_now
#include "../../src/secvx/tls.c"
#undef GetTickCount
#include "cert.h"
int __cdecl printf(const char *, ...); int __cdecl fflush(void *);
static int bad;
static void ok(int good, const char *what, unsigned v) { printf("%s: %s (%08x)\n", good ? "PASS" : "FAIL", what, v); if (!good) bad++; }
static br_ssl_server_context s;
static unsigned char sb[BR_SSL_BUFSIZE_BIDI];
static void to_server(const unsigned char *p, DWORD n)
{
    size_t k;
    while (n) {
        unsigned char *b = br_ssl_engine_recvrec_buf(&s.eng, &k);
        if (!b) return;
        if (k > n) k = n;
        vx_memcpy(b, p, k); br_ssl_engine_recvrec_ack(&s.eng, k); p += k; n -= (DWORD)k;
    }
}
static DWORD from_server(unsigned char *o, DWORD cap)
{
    size_t k; DWORD n = 0; unsigned char *b;
    while ((b = br_ssl_engine_sendrec_buf(&s.eng, &k)) != NULL && n + k <= cap) { vx_memcpy(o + n, b, k); n += (DWORD)k; br_ssl_engine_sendrec_ack(&s.eng, k); }
    return n;
}
static BOOL has_ni(void) { DWORD a = 1, b, c, d; __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d)); return (c & 0x2000002) == 0x2000002; }
static br_ssl_session_cache_lru cache; static unsigned char store[4000]; static BOOL g_check;      /* the certificate is left to VistaExt */
static BOOL g_h2; static const char *h2[] = { "h2" }; static const BYTE *g_list; static DWORD g_listlen;
static tls *begin(unsigned *first)
{
    unsigned char *out = NULL; DWORD n = 0, used;
    static const unsigned char none[1];
    tls *t;
    br_ssl_server_init_full_rsa(&s, CHAIN, 1, &SK);
    br_ssl_engine_set_buffer(&s.eng, sb, sizeof(sb), 1);
    br_ssl_engine_inject_entropy(&s.eng, "1123456789abcdef0123456789abcdef", 32);
    br_ssl_server_set_cache(&s, &cache.vtable);
    if (g_h2) br_ssl_engine_set_protocol_names(&s.eng, h2, 1);
    br_ssl_server_reset(&s);
    t = tls_new(L"x.test", BR_TLS10, 0, !g_check, g_list, g_listlen);
    if (!t) return NULL;
    tls_handshake(t, FALSE, none, 0, &used, &out, &n);
    if (first) { DWORD at = 43 + 1 + out[43]; *first = out[at + 2] << 8 | out[at + 3]; if (*first == 0xFF || *first == 0x5600) *first = out[at + 4] << 8 | out[at + 5]; }
    to_server(out, n);
    HeapFree(GetProcessHeap(), 0, out);
    return t;
}
static SECURITY_STATUS finish(tls *t)
{
    static unsigned char in[70000];
    DWORD have = 0, used, n; unsigned char *out; SECURITY_STATUS st = SEC_I_CONTINUE_NEEDED; int i;
    for (i = 0; i < 10 && (st == SEC_I_CONTINUE_NEEDED || st == SEC_E_INCOMPLETE_MESSAGE); i++) {
        have += from_server(in + have, sizeof(in) - have);
        if (g_check) t->certs.manual = !i && !t->resumed;                    /* (this one would be refused: not looked at in the test) */
        out = NULL; n = 0;
        st = tls_handshake(t, FALSE, in, have, &used, &out, &n);
        if (out) { to_server(out, n); HeapFree(GetProcessHeap(), 0, out); }
        for (n = used; n < have; n++) in[n - used] = in[n];
        have -= used;
    }
    return st;
}
static SECURITY_STATUS send_text(tls *t, unsigned char *msg)
{
    static unsigned char h[200], tr[400];
    SecBuffer a = { t->header, SECBUFFER_STREAM_HEADER, h }, b = { 16, SECBUFFER_DATA, msg }, c = { t->trailer, SECBUFFER_STREAM_TRAILER, tr };
    vx_memcpy(msg, "GET / PASSWORD=1", 16);
    return tls_encrypt(t, &a, &b, &c);
}
int __cdecl main(void)
{
    static unsigned char in[70000], msg[16];
    static const char http[] = "HTTP/1.1 400 Bad Request\r\nContent-Type: text/html\r\n\r\n<html>";
    static const unsigned char big[] = { 23, 3, 3, 0xFF, 0xF0, 1, 2, 3 }, alert[] = { 21, 3, 1, 0 };
    int i; unsigned first = 0; DWORD n, used, rl, pn; unsigned char *out, *plain; SECURITY_STATUS st;
    tls *t;
    br_ssl_session_cache_lru_init(&cache, store, sizeof(store));
    t = begin(&first);
    if (!t) { ok(0, "tls_new", 0); return 1; }
    ok(first == (has_ni() ? 0xC02B : 0xCCA9), has_ni() ? "AES-GCM is asked for first: the processor does it itself" : "ChaCha20 is asked for first", first);
    st = finish(t); ok(st == SEC_E_OK, "connected", st);
    st = send_text(t, msg); ok(st == SEC_E_OK && msg[0] != 'G', "a text is sent", st);
    br_ssl_engine_close(&s.eng);
    n = from_server(in, sizeof(in));
    st = tls_decrypt(t, in, n, &rl, &plain, &pn); ok(st == SEC_I_CONTEXT_EXPIRED, "the server closes: told", st);
    st = send_text(t, msg); ok(st < 0, "after that nothing can be sent: an error, not a success with the plain text", st);
    st = send_text(t, msg); ok(st < 0, "... and the next time", st);
    tls_free(t);
    t = begin(NULL); out = NULL; n = 0;
    st = tls_handshake(t, FALSE, (const unsigned char *)http, sizeof(http) - 1, &used, &out, &n);
    ok(st == SEC_E_ILLEGAL_MESSAGE, "an answer that is not TLS: an error at once", st);
    tls_free(t);
    t = begin(NULL); out = NULL; n = 0;
    st = tls_handshake(t, FALSE, alert, 4, &used, &out, &n);
    ok(st == SEC_E_INCOMPLETE_MESSAGE, "four bytes of a header: more is needed", st);
    st = tls_handshake(t, FALSE, (const unsigned char *)"SSH-", 4, &used, &out, &n);
    ok(st == SEC_E_ILLEGAL_MESSAGE, "four bytes that can be no header", st);
    tls_free(t);
    t = begin(NULL); st = finish(t); ok(st == SEC_E_OK, "connected again", st);
    vx_memcpy(in, big, sizeof(big));
    st = tls_decrypt(t, in, sizeof(big), &rl, &plain, &pn); ok(st == SEC_E_DECRYPT_FAILURE, "a record longer than any may be: an error at once", st);
    tls_free(t);
    /* connections every minute: the certificate is asked for again after five minutes, however busy the server is */
    g_check = TRUE;
    for (i = 0, n = 0; i < 12; i++, g_now += 60000) {
        t = begin(NULL); if (!t) break;
        st = finish(t); if (st) { ok(0, "a connection of the row", st); break; }
        if (t->certs.store) n |= 1 << i;                       /* a whole handshake: the certificate came */
        tls_free(t);
    }
    ok(n == 0x421, "the certificate is looked at every five minutes, the connections between are quick", n);
    /* what the server chose is asked of this connection, not remembered from the one before */
    {
        static const BYTE list[] = { 18,0,0,0, 2,0,0,0, 12,0, 2,'h','2', 8,'h','t','t','p','/','1','.','1' };
        const char *sel;
        g_list = list; g_listlen = sizeof(list); g_h2 = TRUE;
        t = begin(NULL); st = finish(t); sel = br_ssl_engine_get_selected_protocol(&t->cc.eng);
        ok(!st && !t->resumed && sel && !vx_strcmp(sel, "h2"), "h2 is agreed on", st); tls_free(t);
        t = begin(NULL); st = finish(t); sel = br_ssl_engine_get_selected_protocol(&t->cc.eng);
        ok(!st && t->resumed && sel && !vx_strcmp(sel, "h2"), "and again when continued", st); tls_free(t);
        g_h2 = FALSE;
        t = begin(NULL); st = finish(t); sel = br_ssl_engine_get_selected_protocol(&t->cc.eng);
        ok(!st && t->resumed && !sel, "continued by a server that names none: none", st); tls_free(t);
        g_list = NULL; g_listlen = 0;
    }
    /* an old session's secrets do not stay */
    {
        br_ssl_session_parameters z = {0}; int left = 0;
        g_now += 400000; g_list = (const BYTE *)""; t = begin(NULL); finish(t); tls_free(t);
        for (i = 0; i < SESS_CAP; i++) if (g_sess[i].used && g_now - g_sess[i].tick >= 300000 && g_sess[i].sp.session_id_len != z.session_id_len) left++;
        ok(!left, "sessions that are too old are wiped", left);
    }
    /* names of issuers: in order, whatever pieces they come in */
    {
        static BYTE out[4096]; CERT_NAME_BLOB *b = (CERT_NAME_BLOB *)out; const br_ssl_client_certificate_class **p;
        t = begin(NULL); p = &t->asker; names_begin(p);
        name_begin(p, 3); name_part(p, (BYTE *)"ab", 2); name_part(p, (BYTE *)"c", 1); name_begin(p, 0); name_begin(p, 2); name_part(p, (BYTE *)"de", 2);
        tls_issuers(t, out, out);
        ok(t->names_n == 3 && b[0].cbData == 3 && b[0].pbData[2] == 'c' && !b[1].cbData && b[2].cbData == 2 && b[2].pbData[0] == 'd', "issuers in order", t->names_n);
        tls_free(t);
    }
    printf("%d failed\n", bad); fflush(NULL);
    ExitProcess(bad != 0);
}
