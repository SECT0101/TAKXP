/* TAK98 - plain/TLS connections (BearSSL) and a small HTTP/1.1 client. Portable. */
#include "portable.h"
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define closesocket close
#endif
#include "bearssl.h"

extern const br_x509_trust_anchor TAs[];
extern const size_t TAs_NUM;

/* ---------------- entropy ---------------- */
static unsigned char pool[32];
static unsigned long poolCtr;

void conn_add_entropy(const void *d, int n)
{
    br_sha256_context h;
    br_sha256_init(&h);
    br_sha256_update(&h, pool, sizeof pool);
    br_sha256_update(&h, d, n);
    br_sha256_out(&h, pool);
}

int conn_global_init(void)
{
#ifdef _WIN32
    /* Win98: no reliable system RNG import; gather what we can and try CryptoAPI dynamically */
    struct { LARGE_INTEGER pc; DWORD tick; SYSTEMTIME st; MEMORYSTATUS ms; POINT cur; DWORD pid, tid; void *stk; } s;
    HMODULE adv;
    memset(&s, 0, sizeof s);
    QueryPerformanceCounter(&s.pc);
    s.tick = GetTickCount();
    GetSystemTime(&s.st);
    s.ms.dwLength = sizeof s.ms;
    GlobalMemoryStatus(&s.ms);
    GetCursorPos(&s.cur);
    s.pid = GetCurrentProcessId();
    s.tid = GetCurrentThreadId();
    s.stk = &s;
    conn_add_entropy(&s, sizeof s);
    adv = LoadLibraryA("ADVAPI32.DLL");
    if (adv) {
        typedef BOOL (WINAPI *ACQ)(ULONG_PTR *, LPCSTR, LPCSTR, DWORD, DWORD);
        typedef BOOL (WINAPI *GEN)(ULONG_PTR, DWORD, BYTE *);
        typedef BOOL (WINAPI *REL)(ULONG_PTR, DWORD);
        ACQ acq = (ACQ)GetProcAddress(adv, "CryptAcquireContextA");
        GEN gen = (GEN)GetProcAddress(adv, "CryptGenRandom");
        REL rel = (REL)GetProcAddress(adv, "CryptReleaseContext");
        ULONG_PTR prov = 0;
        if (acq && gen && rel && acq(&prov, NULL, NULL, 1 /*PROV_RSA_FULL*/, 0xF0000000 /*VERIFYCONTEXT*/)) {
            BYTE rb[32];
            if (gen(prov, sizeof rb, rb)) conn_add_entropy(rb, sizeof rb);
            rel(prov, 0);
        }
        FreeLibrary(adv);
    }
    {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 0), &w) != 0) return 0;
    }
#else
    unsigned char rb[32];
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) { if (fread(rb, 1, sizeof rb, f) == sizeof rb) conn_add_entropy(rb, sizeof rb); fclose(f); }
#endif
    return 1;
}

/* random bytes for long-lived keys: HMAC-DRBG seeded from the entropy pool plus fresh timing */
int conn_random(void *out, size_t n)
{
    br_hmac_drbg_context d;
    unsigned long t[4];
    t[0] = poolCtr++;
#ifdef _WIN32
    { LARGE_INTEGER pc; QueryPerformanceCounter(&pc); t[1] = pc.LowPart; t[2] = pc.HighPart; t[3] = GetTickCount(); }
#else
    t[1] = (unsigned long)clock(); t[2] = (unsigned long)time(NULL); t[3] = (unsigned long)(size_t)&d;
#endif
    conn_add_entropy(t, sizeof t);
    br_hmac_drbg_init(&d, &br_sha256_vtable, pool, sizeof pool);
    br_hmac_drbg_update(&d, t, sizeof t);
    br_hmac_drbg_generate(&d, out, n);
    conn_add_entropy(out, n > 16 ? 16 : n);     /* move the pool on so the next call differs */
    return 1;
}

static void now_days_secs(uint32_t *days, uint32_t *secs);

static void now_days_secs(uint32_t *days, uint32_t *secs)
{
#ifdef _WIN32
    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER u;
    unsigned long long s;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, &ft);
    u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    s = u.QuadPart / 10000000ULL;              /* seconds since 1601 */
    *days = (uint32_t)(s / 86400ULL) + 584754; /* 1601-01-01 is day 584754 since 0000-01-01 */
    *secs = (uint32_t)(s % 86400ULL);
#else
    time_t t = time(NULL);
    *days = (uint32_t)(t / 86400) + 719528;
    *secs = (uint32_t)(t % 86400);
#endif
}

/* ---------------- PEM / trust anchors / client keys ---------------- */
typedef struct { char name[64]; unsigned char *der; size_t len; } PEMOBJ;

static void pem_dest(void *ctx, const void *src, size_t len)
{
    PEMOBJ *o = (PEMOBJ *)ctx;
    unsigned char *n = (unsigned char *)realloc(o->der, o->len + len);
    if (!n) return;
    memcpy(n + o->len, src, len);
    o->der = n;
    o->len += len;
}

static int pem_load(const char *file, PEMOBJ **out)
{
    br_pem_decoder_context pc;
    int len, n = 0, cap = 0, inobj = 0;
    unsigned char *d = read_file(file, &len);
    const unsigned char *p;
    PEMOBJ *objs = NULL;
    if (!d) return -1;
    br_pem_decoder_init(&pc);
    p = d;
    {
        int extra = 0;
        for (;;) {
            if (len > 0) {
                size_t k = br_pem_decoder_push(&pc, p, len);
                p += k; len -= (int)k;
            } else if (!extra) {
                br_pem_decoder_push(&pc, "\n", 1);       /* file may lack a final newline */
                extra = 1;
            } else break;
            switch (br_pem_decoder_event(&pc)) {
            case BR_PEM_BEGIN_OBJ:
                if (n == cap) {
                    PEMOBJ *no;
                    cap = cap ? cap * 2 : 4;
                    no = (PEMOBJ *)realloc(objs, cap * sizeof(PEMOBJ));
                    if (!no) goto done;
                    objs = no;
                }
                memset(&objs[n], 0, sizeof objs[n]);
                scopy(objs[n].name, br_pem_decoder_name(&pc), sizeof objs[n].name);
                br_pem_decoder_setdest(&pc, pem_dest, &objs[n]);
                inobj = 1;
                break;
            case BR_PEM_END_OBJ:
                if (inobj) n++;
                inobj = 0;
                break;
            case BR_PEM_ERROR:
                goto done;
            }
        }
    }
done:
    free(d);
    *out = objs;
    return n;
}

static void pem_free(PEMOBJ *o, int n)
{
    int i;
    for (i = 0; i < n; i++) free(o[i].der);
    free(o);
}

static void dn_skip(void *ctx, const void *b, size_t len) { (void)ctx; (void)b; (void)len; }

/* days until the first certificate in a PEM file expires (negative once expired). 1 = ok */
int conn_cert_days_left(const char *pemFile, long *daysLeft)
{
    PEMOBJ *o;
    int n = pem_load(pemFile, &o), i, ok = 0;
    for (i = 0; i < n && !ok; i++) {
        br_x509_decoder_context dc;
        uint32_t days, secs;
        if (!strstr(o[i].name, "CERTIFICATE")) continue;
        br_x509_decoder_init(&dc, dn_skip, NULL);
        br_x509_decoder_push(&dc, o[i].der, o[i].len);
        if (br_x509_decoder_last_error(&dc) == 0) {
            now_days_secs(&days, &secs);
            *daysLeft = (long)dc.notafter_days - (long)days;
            ok = 1;
        }
    }
    if (n > 0) pem_free(o, n);
    return ok;
}

typedef struct { unsigned char *buf; size_t len; } DNBUF;
static void dn_append(void *ctx, const void *b, size_t len)
{
    DNBUF *d = (DNBUF *)ctx;
    unsigned char *n = (unsigned char *)realloc(d->buf, d->len + len);
    if (!n) return;
    memcpy(n + d->len, b, len);
    d->buf = n;
    d->len += len;
}

static unsigned char *dupmem(const void *s, size_t n)
{
    unsigned char *d = (unsigned char *)malloc(n ? n : 1);
    if (d && n) memcpy(d, s, n);
    return d;
}

/* PEM file of certificates -> extra trust anchors (CA, or directly trusted leaf) */
static int load_tas(const char *file, br_x509_trust_anchor **out)
{
    PEMOBJ *o;
    int n = pem_load(file, &o), i, k = 0;
    br_x509_trust_anchor *ta;
    if (n <= 0) return n;
    ta = (br_x509_trust_anchor *)calloc(n, sizeof *ta);
    for (i = 0; ta && i < n; i++) {
        br_x509_decoder_context dc;
        DNBUF dn = { NULL, 0 };
        br_x509_pkey *pk;
        if (!strstr(o[i].name, "CERTIFICATE")) continue;
        br_x509_decoder_init(&dc, dn_append, &dn);
        br_x509_decoder_push(&dc, o[i].der, o[i].len);
        pk = br_x509_decoder_get_pkey(&dc);
        if (!pk) { free(dn.buf); continue; }
        ta[k].dn.data = dn.buf;
        ta[k].dn.len = dn.len;
        ta[k].flags = br_x509_decoder_isCA(&dc) ? BR_X509_TA_CA : 0;
        ta[k].pkey.key_type = pk->key_type;
        if (pk->key_type == BR_KEYTYPE_RSA) {
            ta[k].pkey.key.rsa.n = dupmem(pk->key.rsa.n, pk->key.rsa.nlen);
            ta[k].pkey.key.rsa.nlen = pk->key.rsa.nlen;
            ta[k].pkey.key.rsa.e = dupmem(pk->key.rsa.e, pk->key.rsa.elen);
            ta[k].pkey.key.rsa.elen = pk->key.rsa.elen;
        } else {
            ta[k].pkey.key.ec.curve = pk->key.ec.curve;
            ta[k].pkey.key.ec.q = dupmem(pk->key.ec.q, pk->key.ec.qlen);
            ta[k].pkey.key.ec.qlen = pk->key.ec.qlen;
        }
        k++;
    }
    pem_free(o, n);
    *out = ta;
    return k;
}

/* "accept any certificate" X.509 engine: takes the server key from the first cert */
typedef struct {
    const br_x509_class *vtable;
    br_x509_decoder_context dc;
    int first, ok;
    br_x509_pkey pkey;
    unsigned char kb[1100];
} NOVERIFY;

static void nv_dn(void *c, const void *b, size_t l) { (void)c; (void)b; (void)l; }
static void nv_start_chain(const br_x509_class **ctx, const char *sn)
{ NOVERIFY *n = (NOVERIFY *)ctx; (void)sn; n->first = 1; n->ok = 0; }
static void nv_start_cert(const br_x509_class **ctx, uint32_t len)
{ NOVERIFY *n = (NOVERIFY *)ctx; (void)len; if (n->first) br_x509_decoder_init(&n->dc, nv_dn, NULL); }
static void nv_append(const br_x509_class **ctx, const unsigned char *b, size_t len)
{ NOVERIFY *n = (NOVERIFY *)ctx; if (n->first) br_x509_decoder_push(&n->dc, b, len); }
static void nv_end_cert(const br_x509_class **ctx)
{
    NOVERIFY *n = (NOVERIFY *)ctx;
    if (n->first) {
        br_x509_pkey *pk = br_x509_decoder_get_pkey(&n->dc);
        if (pk) {
            n->pkey.key_type = pk->key_type;
            if (pk->key_type == BR_KEYTYPE_RSA && pk->key.rsa.nlen + pk->key.rsa.elen <= sizeof n->kb) {
                memcpy(n->kb, pk->key.rsa.n, pk->key.rsa.nlen);
                memcpy(n->kb + pk->key.rsa.nlen, pk->key.rsa.e, pk->key.rsa.elen);
                n->pkey.key.rsa.n = n->kb; n->pkey.key.rsa.nlen = pk->key.rsa.nlen;
                n->pkey.key.rsa.e = n->kb + pk->key.rsa.nlen; n->pkey.key.rsa.elen = pk->key.rsa.elen;
                n->ok = 1;
            } else if (pk->key_type == BR_KEYTYPE_EC && pk->key.ec.qlen <= sizeof n->kb) {
                memcpy(n->kb, pk->key.ec.q, pk->key.ec.qlen);
                n->pkey.key.ec.curve = pk->key.ec.curve;
                n->pkey.key.ec.q = n->kb; n->pkey.key.ec.qlen = pk->key.ec.qlen;
                n->ok = 1;
            }
        }
    }
    n->first = 0;
}
static unsigned nv_end_chain(const br_x509_class **ctx)
{ NOVERIFY *n = (NOVERIFY *)ctx; return n->ok ? 0 : BR_ERR_X509_NOT_TRUSTED; }
static const br_x509_pkey *nv_get_pkey(const br_x509_class *const *ctx, unsigned *usages)
{
    NOVERIFY *n = (NOVERIFY *)ctx;
    if (usages) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return n->ok ? &n->pkey : NULL;
}
static const br_x509_class NV_VTABLE = {
    sizeof(NOVERIFY), nv_start_chain, nv_start_cert, nv_append, nv_end_cert, nv_end_chain, nv_get_pkey
};

/* ---------------- connection ---------------- */
struct CONN {
    SOCKET s;
    int readMs;                         /* HTTP: how long to wait for the answer */
    int tls;
    char err[160];
    br_ssl_client_context sc;
    br_x509_minimal_context xc;
    NOVERIFY nv;
    br_x509_trust_anchor *tas;          /* built-in + extra */
    int ntas, extraTas;
    br_x509_trust_anchor *extra;
    br_skey_decoder_context kd;
    br_x509_certificate *chain;
    int nchain;
    unsigned char *pend;                /* app data received while writing */
    int pendLen, pendOff;
    unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
};

static void set_nonblock(SOCKET s, int on)
{
#ifdef _WIN32
    u_long v = on ? 1 : 0;
    ioctlsocket(s, FIONBIO, &v);
#else
    int f = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, on ? (f | O_NONBLOCK) : (f & ~O_NONBLOCK));
#endif
}

static int sock_wait(SOCKET s, int forRead, int ms)
{
    fd_set fs;
    struct timeval tv;
    FD_ZERO(&fs);
    FD_SET(s, &fs);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return select((int)s + 1, forRead ? &fs : NULL, forRead ? NULL : &fs, NULL, &tv);
}

/* wait for a non-blocking connect: Windows reports failure in the exception set */
static int connect_wait(SOCKET s, int ms)
{
    fd_set ws, es;
    struct timeval tv;
    int r;
    FD_ZERO(&ws); FD_ZERO(&es);
    FD_SET(s, &ws); FD_SET(s, &es);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    r = select((int)s + 1, NULL, &ws, &es, &tv);
    if (r > 0 && FD_ISSET(s, &es)) return -1;
    return r;
}

static int is_ip(const char *h)
{
    for (; *h; h++) if (!((*h >= '0' && *h <= '9') || *h == '.')) return 0;
    return 1;
}

static const char *tls_err_text(int e)
{
    switch (e) {
    case BR_ERR_X509_NOT_TRUSTED:     return "server certificate not trusted (add the CA file)";
    case BR_ERR_X509_EXPIRED:         return "certificate expired or not yet valid - check the PC clock";
    case BR_ERR_X509_BAD_SERVER_NAME: return "certificate name does not match the host";
    case BR_ERR_X509_CRITICAL_EXTENSION: return "server certificate has a critical extension TAK XP cannot check";
    case BR_ERR_X509_FORBIDDEN_KEY_USAGE: return "server certificate is not allowed for TLS servers (key usage)";
    case BR_ERR_BAD_VERSION:          return "server does not offer TLS 1.0-1.2";
    case BR_ERR_BAD_CIPHER_SUITE:     return "no common cipher suite";
    case BR_ERR_IO:                   return "network error during TLS";
    }
    if (e >= BR_ERR_RECV_FATAL_ALERT && e < BR_ERR_RECV_FATAL_ALERT + 256) return "server rejected us (check client certificate)";
    if (e >= BR_ERR_SEND_FATAL_ALERT) return "TLS alert sent";
    return "TLS error";
}

void conn_close(CONN *c)
{
    int i;
    if (!c) return;
    if (c->s != INVALID_SOCKET) closesocket(c->s);
    for (i = 0; i < c->extraTas; i++) {
        free(c->extra[i].dn.data);
        if (c->extra[i].pkey.key_type == BR_KEYTYPE_RSA) {
            free(c->extra[i].pkey.key.rsa.n); free(c->extra[i].pkey.key.rsa.e);
        } else free(c->extra[i].pkey.key.ec.q);
    }
    free(c->extra);
    if (c->tas != (br_x509_trust_anchor *)TAs) free(c->tas);
    for (i = 0; i < c->nchain; i++) free(c->chain[i].data);
    free(c->chain);
    free(c->pend);
    free(c);
}

const char *conn_last_error(CONN *c) { return c ? c->err : ""; }

static int raw_send_all(SOCKET s, const unsigned char *d, int n)
{
    while (n > 0) {
        int w;
        if (sock_wait(s, 0, 30000) <= 0) return -1;
        w = send(s, (const char *)d, n, 0);
        if (w <= 0) return -1;
        d += w; n -= w;
    }
    return 0;
}

/* run the TLS engine until 'until' state bits appear; ms<0 = 30s handshake/IO limit */
static int tls_step(CONN *c, int ms)
{
    br_ssl_engine_context *eng = &c->sc.eng;
    unsigned st = br_ssl_engine_current_state(eng);
    unsigned char *b;
    size_t len;
    if (st == BR_SSL_CLOSED) return -1;
    if (st & BR_SSL_SENDREC) {
        b = br_ssl_engine_sendrec_buf(eng, &len);
        if (raw_send_all(c->s, b, (int)len) < 0) return -1;
        br_ssl_engine_sendrec_ack(eng, len);
        return 1;
    }
    if (st & BR_SSL_RECVREC) {
        int r = sock_wait(c->s, 1, ms), k;
        if (r < 0) return -1;
        if (r == 0) return 0;
        b = br_ssl_engine_recvrec_buf(eng, &len);
        k = recv(c->s, (char *)b, (int)len, 0);
        if (k <= 0) { br_ssl_engine_close(eng); return -1; }
        br_ssl_engine_recvrec_ack(eng, k);
        return 1;
    }
    return 0;
}

CONN *conn_open(const char *host, int port, const CONNOPT *o, char *err, int errn)
{
    CONN *c;
    struct sockaddr_in a;
    unsigned long ip;
    int r;
    err[0] = 0;
    c = (CONN *)calloc(1, sizeof *c);
    if (!c) { scopy(err, "out of memory", errn); return NULL; }
    c->readMs = o->readTimeoutMs > 0 ? o->readTimeoutMs : 30000;
    c->s = INVALID_SOCKET;
    c->tls = o->tls;
    ip = inet_addr(host);
    if (ip == (unsigned long)INADDR_NONE) {
        struct hostent *h = gethostbyname(host);
        if (!h) { scopy(err, "name lookup failed", errn); conn_close(c); return NULL; }
        memcpy(&ip, h->h_addr_list[0], 4);
    }
    c->s = socket(AF_INET, SOCK_STREAM, 0);
    if (c->s == INVALID_SOCKET) { scopy(err, "no socket", errn); conn_close(c); return NULL; }
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = ip;
    set_nonblock(c->s, 1);
    connect(c->s, (struct sockaddr *)&a, sizeof a);
    r = connect_wait(c->s, o->connectTimeoutMs > 0 ? o->connectTimeoutMs : 15000);
    if (r <= 0) { scopy(err, r == 0 ? "connect timed out" : "connect failed", errn); conn_close(c); return NULL; }
    {
        int se = 0;
#ifdef _WIN32
        int sl = sizeof se;
#else
        socklen_t sl = sizeof se;
#endif
        getsockopt(c->s, SOL_SOCKET, SO_ERROR, (char *)&se, &sl);
        if (se) { scopy(err, "connection refused or unreachable", errn); conn_close(c); return NULL; }
    }
    set_nonblock(c->s, 0);
    if (!c->tls) return c;

    /* trust anchors: built-ins plus optional extra file */
    c->tas = (br_x509_trust_anchor *)TAs;
    c->ntas = (int)TAs_NUM;
    if (o->caFile && o->caFile[0]) {
        int k = load_tas(o->caFile, &c->extra);
        if (k <= 0) { sprintf(err, "cannot read CA file"); conn_close(c); return NULL; }
        c->extraTas = k;
        c->tas = (br_x509_trust_anchor *)malloc((TAs_NUM + k) * sizeof(br_x509_trust_anchor));
        if (!c->tas) { scopy(err, "out of memory", errn); conn_close(c); return NULL; }
        memcpy(c->tas, TAs, TAs_NUM * sizeof(br_x509_trust_anchor));
        memcpy(c->tas + TAs_NUM, c->extra, k * sizeof(br_x509_trust_anchor));
        c->ntas = (int)TAs_NUM + k;
    }
    br_ssl_client_init_full(&c->sc, &c->xc, c->tas, c->ntas);
    {
        uint32_t days, secs;
        now_days_secs(&days, &secs);
        br_x509_minimal_set_time(&c->xc, days, secs);
    }
    if (o->insecure) {
        c->nv.vtable = &NV_VTABLE;
        br_ssl_engine_set_x509(&c->sc.eng, &c->nv.vtable);
    }
    /* optional client certificate */
    if (o->certFile && o->certFile[0] && o->keyFile && o->keyFile[0]) {
        PEMOBJ *co, *ko;
        int nc = pem_load(o->certFile, &co), nk, i, haveKey = 0;
        if (nc <= 0) { scopy(err, "cannot read client certificate file", errn); conn_close(c); return NULL; }
        c->chain = (br_x509_certificate *)calloc(nc, sizeof(br_x509_certificate));
        for (i = 0; c->chain && i < nc; i++) {
            if (!strstr(co[i].name, "CERTIFICATE")) continue;
            c->chain[c->nchain].data = co[i].der;
            c->chain[c->nchain].data_len = co[i].len;
            co[i].der = NULL;
            c->nchain++;
        }
        pem_free(co, nc);
        nk = pem_load(o->keyFile, &ko);
        for (i = 0; i < nk && !haveKey; i++) {
            if (!strstr(ko[i].name, "PRIVATE KEY")) continue;
            if (strstr(ko[i].name, "ENCRYPTED")) {
                scopy(err, "client key is password-protected; export it without a password", errn);
                pem_free(ko, nk); conn_close(c); return NULL;
            }
            br_skey_decoder_init(&c->kd);
            br_skey_decoder_push(&c->kd, ko[i].der, ko[i].len);
            if (br_skey_decoder_last_error(&c->kd) == 0) haveKey = 1;
        }
        if (nk > 0) pem_free(ko, nk);
        if (!haveKey || !c->nchain) { scopy(err, "cannot read client key/certificate", errn); conn_close(c); return NULL; }
        if (br_skey_decoder_key_type(&c->kd) == BR_KEYTYPE_RSA)
            br_ssl_client_set_single_rsa(&c->sc, c->chain, c->nchain, br_skey_decoder_get_rsa(&c->kd),
                                         br_rsa_pkcs1_sign_get_default());
        else
            br_ssl_client_set_single_ec(&c->sc, c->chain, c->nchain, br_skey_decoder_get_ec(&c->kd),
                                        BR_KEYTYPE_SIGN, 0, br_ec_get_default(), br_ecdsa_sign_asn1_get_default());
    }
    br_ssl_engine_set_buffer(&c->sc.eng, c->iobuf, sizeof c->iobuf, 1);
    {
        unsigned char seed[48];
        br_sha256_context h;
        poolCtr++;
        br_sha256_init(&h);
        br_sha256_update(&h, pool, sizeof pool);
        br_sha256_update(&h, &poolCtr, sizeof poolCtr);
        br_sha256_update(&h, &c, sizeof c);
        br_sha256_out(&h, seed);
        memcpy(seed + 32, pool, 16);
        br_ssl_engine_inject_entropy(&c->sc.eng, seed, sizeof seed);
        conn_add_entropy(seed, sizeof seed);
    }
    br_ssl_client_reset(&c->sc, (o->verifyName && !is_ip(host)) ? host : NULL, 0);

    /* handshake: run until the engine can accept application data */
    {
        int guard = 0;
        for (;;) {
            unsigned st = br_ssl_engine_current_state(&c->sc.eng);
            if (st == BR_SSL_CLOSED) {
                int e = br_ssl_engine_last_error(&c->sc.eng);
                sprintf(c->err, "%s (%d)", tls_err_text(e), e);
                scopy(err, c->err, errn);
                conn_close(c);
                return NULL;
            }
            if ((st & BR_SSL_SENDAPP) && !(st & BR_SSL_SENDREC)) break;
            r = tls_step(c, 30000);
            if (r < 0 || (r == 0 && ++guard > 2)) {
                int e = br_ssl_engine_last_error(&c->sc.eng);
                sprintf(c->err, "%s (%d)", e ? tls_err_text(e) : "handshake timed out", e);
                scopy(err, c->err, errn);
                conn_close(c);
                return NULL;
            }
        }
    }
    return c;
}

int conn_write(CONN *c, const void *dv, int n)
{
    const unsigned char *d = (const unsigned char *)dv;
    br_ssl_engine_context *eng;
    int flushed = 0;
    if (!c) return -1;
    if (!c->tls) return raw_send_all(c->s, d, n);
    eng = &c->sc.eng;
    for (;;) {
        unsigned st = br_ssl_engine_current_state(eng);
        unsigned char *b;
        size_t len;
        if (st == BR_SSL_CLOSED) return -1;
        if (st & BR_SSL_SENDREC) { if (tls_step(c, 30000) < 0) return -1; continue; }
        if (n > 0 && (st & BR_SSL_SENDAPP)) {
            b = br_ssl_engine_sendapp_buf(eng, &len);
            if ((int)len > n) len = n;
            memcpy(b, d, len);
            br_ssl_engine_sendapp_ack(eng, len);
            d += len; n -= (int)len;
            continue;
        }
        if (n == 0) {
            if (!flushed) { br_ssl_engine_flush(eng, 0); flushed = 1; continue; }
            return 0;
        }
        if (st & BR_SSL_RECVAPP) {                       /* stash incoming app data */
            unsigned char *np;
            b = br_ssl_engine_recvapp_buf(eng, &len);
            np = (unsigned char *)realloc(c->pend, c->pendLen + len);
            if (!np) return -1;
            c->pend = np;
            memcpy(c->pend + c->pendLen, b, len);
            c->pendLen += (int)len;
            br_ssl_engine_recvapp_ack(eng, len);
            continue;
        }
        if (st & BR_SSL_RECVREC) { if (tls_step(c, 30000) <= 0) return -1; continue; }
        return -1;
    }
}

int conn_read(CONN *c, void *dv, int n, int ms)
{
    unsigned char *d = (unsigned char *)dv;
    br_ssl_engine_context *eng;
    if (!c) return -1;
    if (c->pendOff < c->pendLen) {
        int k = c->pendLen - c->pendOff;
        if (k > n) k = n;
        memcpy(d, c->pend + c->pendOff, k);
        c->pendOff += k;
        if (c->pendOff == c->pendLen) c->pendOff = c->pendLen = 0;
        return k;
    }
    if (!c->tls) {
        int r = sock_wait(c->s, 1, ms), k;
        if (r < 0) return -1;
        if (r == 0) return 0;
        k = recv(c->s, (char *)d, n, 0);
        return k > 0 ? k : -1;
    }
    eng = &c->sc.eng;
    for (;;) {
        unsigned st = br_ssl_engine_current_state(eng);
        unsigned char *b;
        size_t len;
        int r;
        if (st == BR_SSL_CLOSED) return -1;
        if (st & BR_SSL_RECVAPP) {
            b = br_ssl_engine_recvapp_buf(eng, &len);
            if ((int)len > n) len = n;
            memcpy(d, b, len);
            br_ssl_engine_recvapp_ack(eng, len);
            return (int)len;
        }
        r = tls_step(c, ms);
        if (r < 0) return -1;
        if (r == 0) return 0;
    }
}

/* ---------------- HTTP ---------------- */
int url_split(const char *url, int *tls, char *host, int hn, int *port, char *path, int pn)
{
    const char *p = url, *h, *e;
    int i = 0;
    if (!strncmp(p, "https://", 8)) { *tls = 1; *port = 443; p += 8; }
    else if (!strncmp(p, "http://", 7)) { *tls = 0; *port = 80; p += 7; }
    else return 0;
    h = p;
    while (*p && *p != '/' && *p != ':') p++;
    if (p - h >= hn || p == h) return 0;
    memcpy(host, h, p - h);
    host[p - h] = 0;
    if (*p == ':') { *port = atoi(p + 1); while (*p && *p != '/') p++; }
    e = *p ? p : "/";
    while (e[i] && i < pn - 1) { path[i] = e[i]; i++; }
    path[i] = 0;
    return 1;
}

static int read_line(CONN *c, char *line, int n, unsigned char *buf, int *blen)
{
    /* consumes from buf (leftover) then connection */
    int i = 0;
    for (;;) {
        while (*blen > 0) {
            char ch = (char)buf[0];
            memmove(buf, buf + 1, --(*blen));
            if (ch == '\n') { while (i > 0 && line[i - 1] == '\r') i--; line[i] = 0; return i; }
            if (i < n - 1) line[i++] = ch;
        }
        {
            int k = conn_read(c, buf, 512, c->readMs);
            if (k <= 0) return -1;
            *blen = k;
        }
    }
}

static int read_exact(CONN *c, unsigned char *dst, int n, unsigned char *buf, int *blen)
{
    while (n > 0) {
        int k;
        if (*blen > 0) {
            k = *blen < n ? *blen : n;
            memcpy(dst, buf, k);
            memmove(buf, buf + k, *blen - k);
            *blen -= k;
        } else {
            k = conn_read(c, dst, n, c->readMs);
            if (k <= 0) return -1;
        }
        dst += k; n -= k;
    }
    return 0;
}

int http_get(CONN *c, const char *host, const char *path, unsigned char **body, int *blenOut, int *keepAlive)
{
    return http_request(c, "GET", host, path, NULL, NULL, 0, body, blenOut, keepAlive);
}

int http_request(CONN *c, const char *method, const char *host, const char *path, const char *ctype,
                 const unsigned char *reqBody, int reqLen, unsigned char **body, int *blenOut, int *keepAlive)
{
    return http_request_ex(c, method, host, path, ctype, NULL, reqBody, reqLen, body, blenOut, keepAlive);
}

/* same, with extra header lines ("Name: value\r\n...") such as Authorization or Accept */
int http_request_ex(CONN *c, const char *method, const char *host, const char *path, const char *ctype,
                    const char *extra, const unsigned char *reqBody, int reqLen,
                    unsigned char **body, int *blenOut, int *keepAlive)
{
    char req[2048], line[1024];
    unsigned char buf[512];
    int blen = 0, status = 0, clen = -1, chunked = 0, close = 0, total = 0, cap = 0;
    unsigned char *out = NULL;
    *body = NULL; *blenOut = 0; *keepAlive = 0;
    if (!extra) extra = "";
    if (strlen(path) + strlen(host) + (ctype ? strlen(ctype) : 0) + strlen(extra) > 1500) return -1;
    if (reqBody || !strcmp(method, "POST") || !strcmp(method, "PUT"))
        sprintf(req, "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " APP_NAME "/" APP_VER "\r\n%s"
                     "Content-Type: %s\r\nContent-Length: %d\r\nConnection: keep-alive\r\n\r\n",
                method, path, host, extra, ctype ? ctype : "application/octet-stream", reqLen);
    else
        sprintf(req, "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " APP_NAME "/" APP_VER "\r\n%s"
                     "%sConnection: keep-alive\r\n\r\n", method, path, host, extra,
                strstr(extra, "Accept:") ? "" : "Accept: */*\r\n");
    if (conn_write(c, req, (int)strlen(req)) < 0) return -1;
    if (reqLen > 0 && conn_write(c, reqBody, reqLen) < 0) return -1;
    if (read_line(c, line, sizeof line, buf, &blen) < 0) return -1;
    if (strncmp(line, "HTTP/1.", 7)) return -1;
    status = atoi(line + 9);
    for (;;) {
        int k = read_line(c, line, sizeof line, buf, &blen);
        if (k < 0) return -1;
        if (k == 0) break;
        if (!strncmp(line, "Content-Length:", 15) || !strncmp(line, "content-length:", 15)) clen = atoi(line + 15);
        else if ((!strncmp(line, "Transfer-Encoding:", 18) || !strncmp(line, "transfer-encoding:", 18)) && strstr(line, "chunked")) chunked = 1;
        else if ((!strncmp(line, "Connection:", 11) || !strncmp(line, "connection:", 11)) && (strstr(line, "close") || strstr(line, "Close"))) close = 1;
    }
    if (chunked) {
        for (;;) {
            int sz;
            if (read_line(c, line, sizeof line, buf, &blen) < 0) { free(out); return -1; }
            sz = (int)strtol(line, NULL, 16);
            if (sz <= 0) { read_line(c, line, sizeof line, buf, &blen); break; }
            if (total + sz > 32 * 1024 * 1024) { free(out); return -1; }
            if (total + sz > cap) {
                unsigned char *n2;
                cap = (total + sz) * 2;
                n2 = (unsigned char *)realloc(out, cap + 1);
                if (!n2) { free(out); return -1; }
                out = n2;
            }
            if (read_exact(c, out + total, sz, buf, &blen) < 0) { free(out); return -1; }
            total += sz;
            if (read_line(c, line, sizeof line, buf, &blen) < 0) { free(out); return -1; }
        }
    } else if (clen >= 0) {
        if (clen > 32 * 1024 * 1024) return -1;
        out = (unsigned char *)malloc(clen + 1);
        if (!out) return -1;
        if (read_exact(c, out, clen, buf, &blen) < 0) { free(out); return -1; }
        total = clen;
    } else {                                        /* read to close */
        cap = 65536;
        out = (unsigned char *)malloc(cap + 1);
        if (!out) return -1;
        if (blen) { memcpy(out, buf, blen); total = blen; blen = 0; }
        for (;;) {
            int k;
            if (total == cap) {
                unsigned char *n2;
                if (cap > 32 * 1024 * 1024) break;
                cap *= 2;
                n2 = (unsigned char *)realloc(out, cap + 1);
                if (!n2) break;
                out = n2;
            }
            k = conn_read(c, out + total, cap - total, c->readMs);
            if (k <= 0) break;
            total += k;
        }
        close = 1;
    }
    if (out) out[total] = 0;
    *body = out;
    *blenOut = total;
    *keepAlive = !close;
    return status;
}

void sha256_hex(const void *d, int n, char *out)
{
    br_sha256_context h;
    unsigned char v[32];
    int i;
    br_sha256_init(&h);
    br_sha256_update(&h, d, n);
    br_sha256_out(&h, v);
    for (i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", v[i]);
    out[64] = 0;
}
