/* TAK98 - networking: mesh multicast, server stream thread (plain/TLS), direct messages, logging */
#include "takxp.h"

int  meshOk, streamState;               /* streamState: 0 down, 1 connecting, 2 up */
char streamErr[160];
char myIp[20];

static SOCKET sSA = INVALID_SOCKET, sChat = INVALID_SOCKET, sDM = INVALID_SOCKET;

/* ---------------- logging ---------------- */
void cot_log(const char *dir, const char *xml, int n)
{
    char path[MAX_PATH + 32], hdr[40];
    SYSTEMTIME st;
    HANDLE h;
    DWORD w;
    if (!cfg.logCot) return;
    GetLocalTime(&st);
    sprintf(path, "%sLOGS", exeDir);
    CreateDirectoryA(path, NULL);
    sprintf(path + strlen(path), "\\COT%04d%02d%02d.LOG", st.wYear, st.wMonth, st.wDay);
    h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SetFilePointer(h, 0, NULL, FILE_END);
    sprintf(hdr, "%02d:%02d:%02d %s ", st.wHour, st.wMinute, st.wSecond, dir);
    WriteFile(h, hdr, (DWORD)strlen(hdr), &w, NULL);
    WriteFile(h, xml, n, &w, NULL);
    WriteFile(h, "\r\n", 2, &w, NULL);
    CloseHandle(h);
}

/* ---------------- mesh ---------------- */
static void find_my_ip(void)
{
    char name[256];
    struct hostent *h;
    int i;
    myIp[0] = 0;
    if (cfg.iface[0]) { scopy(myIp, cfg.iface, sizeof myIp); return; }
    if (gethostname(name, sizeof name) != 0) return;
    h = gethostbyname(name);
    if (!h) return;
    for (i = 0; h->h_addr_list[i]; i++) {
        struct in_addr a;
        memcpy(&a, h->h_addr_list[i], 4);
        if ((ntohl(a.s_addr) >> 24) != 127) { scopy(myIp, inet_ntoa(a), sizeof myIp); return; }
    }
}

static SOCKET mcast_open(const char *grp, int port, UINT msg)
{
    SOCKET s;
    BOOL on = TRUE;
    struct sockaddr_in a;
    struct ip_mreq mr;
    int ttl = cfg.ttl;
    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return s;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char *)&on, sizeof on);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0) { closesocket(s); return INVALID_SOCKET; }
    mr.imr_multiaddr.s_addr = inet_addr(grp);
    mr.imr_interface.s_addr = cfg.iface[0] ? inet_addr(cfg.iface) : htonl(INADDR_ANY);
    setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char *)&mr, sizeof mr);
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, (char *)&ttl, sizeof ttl);
    if (cfg.iface[0]) {
        struct in_addr ia;
        ia.s_addr = inet_addr(cfg.iface);
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (char *)&ia, sizeof ia);
    }
    WSAAsyncSelect(s, hMain, msg, FD_READ);
    return s;
}

static void mcast_send(SOCKET s, const char *grp, int port, const char *d, int len)
{
    struct sockaddr_in a;
    if (s == INVALID_SOCKET) return;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = inet_addr(grp);
    sendto(s, d, len, 0, (struct sockaddr *)&a, sizeof a);
}

void mesh_stop(void)
{
    httpd_stop();
    if (sSA != INVALID_SOCKET) { closesocket(sSA); sSA = INVALID_SOCKET; }
    if (sChat != INVALID_SOCKET) { closesocket(sChat); sChat = INVALID_SOCKET; }
    if (sDM != INVALID_SOCKET) { closesocket(sDM); sDM = INVALID_SOCKET; }
    meshOk = 0;
}

void mesh_start(void)
{
    mesh_stop();
    find_my_ip();
    if (!cfg.mesh) return;
    sSA = mcast_open(SA_GROUP, SA_PORT, WM_SOCK_SA);
    sChat = mcast_open(CHAT_GROUP, CHAT_PORT, WM_SOCK_CHAT);
    meshOk = (sSA != INVALID_SOCKET);
    dm_listen_start();
    httpd_start();
}

void mesh_send_sa(const char *d, int n) { if (cfg.mesh) mcast_send(sSA, SA_GROUP, SA_PORT, d, n); }
void mesh_send_chat(const char *d, int n) { if (cfg.mesh) mcast_send(sChat, CHAT_GROUP, CHAT_PORT, d, n); }

void mesh_read(SOCKET s)
{
    static char buf[65536 + 1];
    EVT e;
    int n = recv(s, buf, 65536, 0);
    if (n <= 0) return;
    if (n >= 3 && (unsigned char)buf[0] == 0xbf && (unsigned char)buf[2] == 0xbf) {
        if (pb_takmsg((const unsigned char *)buf + 3, n - 3, &e)) handle_event(&e, 'M', NULL, 0);
        return;
    }
    buf[n] = 0;
    if (parse_xml_event(buf, &e)) handle_event(&e, 'M', buf, n);
}

/* ---------------- direct messages: TCP 4242 ---------------- */
#define DMS 8
static struct { SOCKET s; char *buf; int len; } dms[DMS];

void dm_listen_start(void)
{
    struct sockaddr_in a;
    BOOL on = TRUE;
    if (sDM != INVALID_SOCKET) return;
    sDM = socket(AF_INET, SOCK_STREAM, 0);
    if (sDM == INVALID_SOCKET) return;
    setsockopt(sDM, SOL_SOCKET, SO_REUSEADDR, (char *)&on, sizeof on);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(DM_PORT);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sDM, (struct sockaddr *)&a, sizeof a) != 0 || listen(sDM, 4) != 0) {
        closesocket(sDM); sDM = INVALID_SOCKET; return;
    }
    WSAAsyncSelect(sDM, hMain, WM_SOCK_DM, FD_ACCEPT);
}

static void dm_flush(int i, int final)
{
    char *p;
    EVT e;
    if (!dms[i].buf) return;
    dms[i].buf[dms[i].len] = 0;
    for (;;) {
        char *st = strstr(dms[i].buf, "<event"), *en;
        if (!st) break;
        en = strstr(st, "</event>");
        if (!en) break;
        en += 8;
        {
            char save = *en;
            *en = 0;
            if (parse_xml_event(st, &e)) handle_event(&e, 'M', st, (int)(en - st));
            *en = save;
        }
        p = en;
        memmove(dms[i].buf, p, dms[i].len - (p - dms[i].buf) + 1);
        dms[i].len -= (int)(p - dms[i].buf);
    }
    if (final) {
        closesocket(dms[i].s);
        free(dms[i].buf);
        dms[i].buf = NULL; dms[i].len = 0; dms[i].s = INVALID_SOCKET;
    }
}

void dm_on_accept(void)
{
    SOCKET s = accept(sDM, NULL, NULL);
    int i;
    if (s == INVALID_SOCKET) return;
    for (i = 0; i < DMS; i++) if (!dms[i].buf) break;
    if (i == DMS) { closesocket(s); return; }
    dms[i].s = s;
    dms[i].buf = (char *)malloc(65536 + 1);
    dms[i].len = 0;
    if (!dms[i].buf) { closesocket(s); return; }
    WSAAsyncSelect(s, hMain, WM_SOCK_DMC, FD_READ | FD_CLOSE);
}

void dm_on_sock(SOCKET s, LPARAM lp)
{
    int i;
    for (i = 0; i < DMS; i++) if (dms[i].buf && dms[i].s == s) break;
    if (i == DMS) { closesocket(s); return; }
    if (WSAGETSELECTEVENT(lp) == FD_READ) {
        int n = recv(s, dms[i].buf + dms[i].len, 65536 - dms[i].len, 0);
        if (n > 0) { dms[i].len += n; dm_flush(i, 0); if (dms[i].len >= 65536) dm_flush(i, 1); }
        else dm_flush(i, 1);
    } else dm_flush(i, 1);
}

typedef struct { char ip[20]; int port; int n; char data[1]; } DMJOB;

static DWORD WINAPI dm_thread(LPVOID p)
{
    DMJOB *j = (DMJOB *)p;
    CONNOPT o;
    char err[160];
    CONN *c;
    memset(&o, 0, sizeof o);
    o.connectTimeoutMs = 6000;
    c = conn_open(j->ip, j->port, &o, err, sizeof err);
    if (c) {
        if (conn_write(c, j->data, j->n) < 0) strcpy(err, "send failed");
        else err[0] = 0;
        conn_close(c);
    }
    if (err[0]) {
        char *t = (char *)malloc(220);
        if (t) { sprintf(t, "Direct message to %s failed: %s", j->ip, err); PostMessageA(hMain, WM_DM_RESULT, 0, (LPARAM)t); }
    }
    free(j);
    return 0;
}

void dm_send(const char *endpoint, const char *xml, int n)
{
    /* endpoint "ip:port:tcp" */
    DMJOB *j;
    char ip[20];
    int port = DM_PORT, i = 0;
    DWORD id;
    HANDLE h;
    while (endpoint[i] && endpoint[i] != ':' && i < 19) { ip[i] = endpoint[i]; i++; }
    ip[i] = 0;
    if (endpoint[i] == ':') port = atoi(endpoint + i + 1);
    if (!ip[0] || ip[0] == '*' || inet_addr(ip) == INADDR_NONE || port <= 0) return;
    j = (DMJOB *)malloc(sizeof(DMJOB) + n);
    if (!j) return;
    scopy(j->ip, ip, sizeof j->ip);
    j->port = port;
    j->n = n;
    memcpy(j->data, xml, n);
    h = CreateThread(NULL, 0, dm_thread, j, 0, &id);
    if (h) CloseHandle(h); else free(j);
}

/* ---------------- server stream thread ---------------- */
typedef struct OUTQ { struct OUTQ *next; int n; char d[1]; } OUTQ;
static CRITICAL_SECTION scs;
static int scsInit;
static OUTQ *qHead, *qTail;
static int qCount;
static HANDLE hStream;
static volatile int streamRun;
static volatile long streamGen;
static struct {
    char host[128], ca[MAX_PATH], cert[MAX_PATH], key[MAX_PATH];
    int port, tls, verifyName, insecure;
} sopt;
static char rx[65536 + 1];
static int rxlen;

typedef struct { long gen; int n; char d[1]; } SDATA;

static void post_state(long gen, int st, const char *err)
{
    char *t = NULL;
    if (err && err[0]) { t = (char *)malloc(strlen(err) + 1); if (t) strcpy(t, err); }
    if (!PostMessageA(hMain, WM_STREAM_STATE, (WPARAM)((gen << 4) | st), (LPARAM)t)) free(t);
}

static int sleep_while(long gen, int ms)
{
    while (ms > 0) {
        if (!streamRun || gen != streamGen) return 0;
        Sleep(250);
        ms -= 250;
    }
    return streamRun && gen == streamGen;
}

static DWORD WINAPI stream_thread(LPVOID p)
{
    long gen = (long)(INT_PTR)p;
    char buf[8192];
    while (streamRun && gen == streamGen) {
        CONNOPT o;
        CONN *c;
        char err[160];
        memset(&o, 0, sizeof o);
        o.tls = sopt.tls;
        o.verifyName = sopt.verifyName;
        o.insecure = sopt.insecure;
        o.caFile = sopt.ca;
        o.certFile = sopt.cert;
        o.keyFile = sopt.key;
        o.connectTimeoutMs = 15000;
        post_state(gen, 1, NULL);
        c = conn_open(sopt.host, sopt.port, &o, err, sizeof err);
        if (!c) {
            post_state(gen, 0, err);
            if (!sleep_while(gen, 10000)) break;
            continue;
        }
        post_state(gen, 2, NULL);
        while (streamRun && gen == streamGen) {
            OUTQ *q;
            int n, bad = 0;
            for (;;) {
                EnterCriticalSection(&scs);
                q = qHead;
                if (q) { qHead = q->next; if (!qHead) qTail = NULL; qCount--; }
                LeaveCriticalSection(&scs);
                if (!q) break;
                if (conn_write(c, q->d, q->n) < 0) bad = 1;
                free(q);
                if (bad) break;
            }
            if (bad) { strcpy(err, "send failed"); break; }
            n = conn_read(c, buf, sizeof buf, 250);
            if (n < 0) { strcpy(err, "connection closed"); break; }
            if (n > 0) {
                SDATA *d = (SDATA *)malloc(sizeof(SDATA) + n);
                if (d) {
                    d->gen = gen; d->n = n;
                    memcpy(d->d, buf, n);
                    if (!PostMessageA(hMain, WM_STREAM_DATA, 0, (LPARAM)d)) free(d);
                }
            }
        }
        conn_close(c);
        if (!streamRun || gen != streamGen) break;
        post_state(gen, 0, err);
        if (!sleep_while(gen, 5000)) break;
    }
    return 0;
}

static void q_clear(void)
{
    EnterCriticalSection(&scs);
    while (qHead) { OUTQ *n = qHead->next; free(qHead); qHead = n; }
    qTail = NULL; qCount = 0;
    LeaveCriticalSection(&scs);
}

void stream_stop(void)
{
    streamRun = 0;
    InterlockedIncrement((LONG *)&streamGen);
    if (hStream) { WaitForSingleObject(hStream, 1500); CloseHandle(hStream); hStream = NULL; }
    if (scsInit) q_clear();
    streamState = 0;
    rxlen = 0;
}

void stream_start(void)
{
    DWORD id;
    if (!scsInit) { InitializeCriticalSection(&scs); scsInit = 1; }
    stream_stop();
    streamErr[0] = 0;
    if (!cfg.tcp || !cfg.host[0]) return;
    scopy(sopt.host, cfg.host, sizeof sopt.host);
    sopt.port = cfg.port;
    sopt.tls = cfg.tls;
    sopt.verifyName = cfg.verifyName;
    sopt.insecure = cfg.insecure;
    scopy(sopt.ca, cfg.caFile, sizeof sopt.ca);
    scopy(sopt.cert, cfg.certFile, sizeof sopt.cert);
    scopy(sopt.key, cfg.keyFile, sizeof sopt.key);
    streamRun = 1;
    InterlockedIncrement((LONG *)&streamGen);
    hStream = CreateThread(NULL, 0, stream_thread, (LPVOID)(INT_PTR)streamGen, 0, &id);
    streamState = 1;
}

void stream_send(const char *d, int n)
{
    OUTQ *q;
    if (streamState != 2 || !scsInit) return;
    q = (OUTQ *)malloc(sizeof(OUTQ) + n);
    if (!q) return;
    q->next = NULL; q->n = n;
    memcpy(q->d, d, n);
    EnterCriticalSection(&scs);
    if (qCount > 200) { free(q); }
    else {
        if (qTail) qTail->next = q; else qHead = q;
        qTail = q;
        qCount++;
    }
    LeaveCriticalSection(&scs);
}

static void stream_process(void)
{
    EVT e;
    for (;;) {
        if (rxlen <= 0) return;
        if ((unsigned char)rx[0] == 0xbf) {
            const unsigned char *p = (const unsigned char *)rx + 1, *end = (const unsigned char *)rx + rxlen;
            unsigned long long L;
            int used;
            if (!pb_varint(&p, end, &L)) return;
            if (L > 60000) { rxlen = 0; return; }
            if ((unsigned long long)(end - p) < L) return;
            if (pb_takmsg(p, (int)L, &e)) handle_event(&e, 'S', NULL, 0);
            used = (int)((p - (const unsigned char *)rx) + (int)L);
            memmove(rx, rx + used, rxlen - used);
            rxlen -= used;
            continue;
        }
        {
            char *st, *en, save;
            int used;
            rx[rxlen] = 0;
            st = strstr(rx, "<event");
            if (!st) {
                if (rxlen > 32) { memmove(rx, rx + rxlen - 16, 16); rxlen = 16; }
                return;
            }
            en = strstr(st, "</event>");
            if (!en) {
                if (st > rx) { memmove(rx, st, rxlen - (st - rx)); rxlen -= (int)(st - rx); }
                if (rxlen > 60000) rxlen = 0;
                return;
            }
            en += 8;
            save = *en; *en = 0;
            if (parse_xml_event(st, &e)) handle_event(&e, 'S', st, (int)(en - st));
            *en = save;
            used = (int)(en - rx);
            memmove(rx, rx + used, rxlen - used);
            rxlen -= used;
        }
    }
}

/* called from WM_STREAM_DATA */
void stream_on_data(int unused, char *p)
{
    SDATA *d = (SDATA *)p;
    (void)unused;
    if (d->gen == streamGen) {
        int n = d->n;
        if (rxlen + n > 65536) rxlen = 0;
        if (n <= 65536) { memcpy(rx + rxlen, d->d, n); rxlen += n; stream_process(); }
    }
    free(d);
}

long stream_generation(void) { return streamGen; }

void net_start(void)
{
    mesh_start();
    stream_start();
}

void net_stop(void)
{
    int i;
    mesh_stop();
    stream_stop();
    for (i = 0; i < DMS; i++) if (dms[i].buf) dm_flush(i, 1);
}

/* ---------------- package file server for mesh peers (GET /getfile?hash=...) ---------------- */
static SOCKET sHttpd = INVALID_SOCKET;
static CRITICAL_SECTION hcs;
static int hcsInit;
static struct { char sha[72]; char path[MAX_PATH * 2]; } served[32];
static int nserved;

void httpd_register(const char *sha, const char *path)
{
    int i;
    if (!hcsInit) { InitializeCriticalSection(&hcs); hcsInit = 1; }
    EnterCriticalSection(&hcs);
    for (i = 0; i < nserved; i++) if (!lstrcmpiA(served[i].sha, sha)) break;
    if (i == nserved) {
        if (nserved == 32) { memmove(served, served + 1, 31 * sizeof served[0]); nserved--; i = 31; }
        nserved++;
    }
    scopy(served[i].sha, sha, sizeof served[i].sha);
    scopy(served[i].path, path, sizeof served[i].path);
    LeaveCriticalSection(&hcs);
}

void httpd_stop(void)
{
    if (sHttpd != INVALID_SOCKET) { closesocket(sHttpd); sHttpd = INVALID_SOCKET; }
}

void httpd_start(void)
{
    struct sockaddr_in a;
    BOOL on = TRUE;
    httpd_stop();
    if (!hcsInit) { InitializeCriticalSection(&hcs); hcsInit = 1; }
    if (!cfg.mesh || cfg.pkgPort <= 0) return;
    sHttpd = socket(AF_INET, SOCK_STREAM, 0);
    if (sHttpd == INVALID_SOCKET) return;
    setsockopt(sHttpd, SOL_SOCKET, SO_REUSEADDR, (char *)&on, sizeof on);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)cfg.pkgPort);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sHttpd, (struct sockaddr *)&a, sizeof a) != 0 || listen(sHttpd, 4) != 0) {
        diag("package server: port %d is busy", cfg.pkgPort);
        closesocket(sHttpd); sHttpd = INVALID_SOCKET;
        return;
    }
    WSAAsyncSelect(sHttpd, hMain, WM_SOCK_HTTPD, FD_ACCEPT);
}

static void http_reply(SOCKET s, const char *status, const char *body)
{
    char h[300];
    sprintf(h, "HTTP/1.0 %s\r\nContent-Type: text/plain\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
            status, (int)strlen(body), body);
    send(s, h, (int)strlen(h), 0);
}

static DWORD WINAPI httpd_thread(LPVOID p)
{
    SOCKET s = (SOCKET)(INT_PTR)p;
    char req[2048], sha[72] = "", path[MAX_PATH * 2] = "";
    int n = 0, i;
    fd_set fs;
    struct timeval tv;
    while (n < (int)sizeof req - 1) {
        int k;
        FD_ZERO(&fs); FD_SET(s, &fs);
        tv.tv_sec = 10; tv.tv_usec = 0;
        if (select(0, &fs, NULL, NULL, &tv) <= 0) break;
        k = recv(s, req + n, sizeof req - 1 - n, 0);
        if (k <= 0) break;
        n += k;
        req[n] = 0;
        if (strstr(req, "\r\n\r\n")) break;
    }
    req[n] = 0;
    if (!strncmp(req, "GET ", 4)) {
        char *h = strstr(req, "hash=");
        if (!h) h = strstr(req, "file=");
        if (h) {
            h += 5;
            for (i = 0; i < 70 && h[i] && h[i] != '&' && h[i] != ' '; i++) sha[i] = h[i];
            sha[i] = 0;
        }
    }
    EnterCriticalSection(&hcs);
    for (i = 0; i < nserved; i++) if (sha[0] && !lstrcmpiA(served[i].sha, sha)) { strcpy(path, served[i].path); break; }
    LeaveCriticalSection(&hcs);
    if (!path[0]) http_reply(s, "404 Not Found", "not found");
    else {
        int len;
        unsigned char *d = read_file(path, &len);
        if (!d) http_reply(s, "404 Not Found", "gone");
        else {
            char h[300];
            int off = 0;
            sprintf(h, "HTTP/1.0 200 OK\r\nContent-Type: application/zip\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", len);
            send(s, h, (int)strlen(h), 0);
            while (off < len) {
                int k = send(s, (const char *)d + off, len - off > 8192 ? 8192 : len - off, 0);
                if (k <= 0) break;
                off += k;
            }
            free(d);
            diag("package server: sent %d bytes (%s)", off, sha);
        }
    }
    closesocket(s);
    return 0;
}

void httpd_on_accept(void)
{
    SOCKET s = accept(sHttpd, NULL, NULL);
    u_long nb = 0;
    DWORD id;
    HANDLE h;
    if (s == INVALID_SOCKET) return;
    WSAAsyncSelect(s, hMain, 0, 0);          /* back to a blocking socket for the worker */
    ioctlsocket(s, FIONBIO, &nb);
    h = CreateThread(NULL, 0, httpd_thread, (LPVOID)(INT_PTR)s, 0, &id);
    if (h) CloseHandle(h); else closesocket(s);
}

/* ---------------- gateway: mesh <-> server <-> radio ---------------- */
static unsigned long gwSeen[256];
static int gwPos;

static int gw_dup(unsigned long key)
{
    int i;
    for (i = 0; i < 256; i++) if (gwSeen[i] == key) return 1;
    gwSeen[gwPos] = key;
    gwPos = (gwPos + 1) % 256;
    return 0;
}

static int gw_build(const EVT *e, char *out, int max)
{
    char t[32], s[32], cs[128], team[64], role[64], txt[1200], from[128], room[160];
    iso_now(t, 0);
    iso_now(s, e->staleSecs > 0 ? e->staleSecs : 300);
    xesc(e->cs, cs, sizeof cs);
    if (!strcmp(e->type, "b-t-f")) {
        xesc(e->chatText, txt, sizeof txt);
        xesc(e->chatFrom, from, sizeof from);
        xesc(e->chatRoom[0] ? e->chatRoom : ALLCHAT, room, sizeof room);
        return _snprintf(out, max,
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<event version=\"2.0\" uid=\"%s\" type=\"b-t-f\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-g-i-g-o\">"
            "<point lat=\"0\" lon=\"0\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
            "<detail><__chat parent=\"RootContactGroup\" groupOwner=\"false\" chatroom=\"%s\" id=\"%s\" senderCallsign=\"%s\"/>"
            "<remarks to=\"%s\">%s</remarks></detail></event>",
            e->uid, t, t, s, room, e->chatId[0] ? e->chatId : room, from, room, txt);
    }
    xesc(e->team, team, sizeof team);
    xesc(e->role, role, sizeof role);
    return _snprintf(out, max,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"%s\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"%s\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/>"
        "<detail><contact callsign=\"%s\"/>%s%s%s%s%s</detail></event>",
        e->uid, e->type, t, t, s, e->how[0] ? e->how : "m-g", e->lat, e->lon, cs,
        e->team[0] ? "<__group name=\"" : "", e->team[0] ? team : "", e->team[0] ? "\" role=\"" : "",
        e->team[0] ? role : "", e->team[0] ? "\"/>" : "");
}

void gateway_forward(const EVT *e, char via, const char *raw, int rawLen)
{
    static char buf[16384];
    int n, person;
    unsigned long key;
    if (!cfg.gateway) return;
    person = !strncmp(e->type, "a-f-G-U-C", 9) || !strncmp(e->type, "b-t-f", 5) || !strncmp(e->type, "b-a-", 4) ||
             !strcmp(e->type, "t-x-d-d") || e->linkUid[0] || !strncmp(e->type, "u-d-", 4) || !strcmp(e->type, "b-m-r");
    if (!person && !cfg.gatewayAll) return;
    if (!strncmp(e->type, "b-f-t-", 6)) return;           /* package links point at the sender's network */
    key = crc32_buf((const unsigned char *)e->uid, (int)strlen(e->uid)) ^ (unsigned long)(e->lat * 1e5) ^ ((unsigned long)(e->lon * 1e5) << 7);
    if (raw && rawLen > 0) key ^= crc32_buf((const unsigned char *)raw, rawLen > 4096 ? 4096 : rawLen);
    if (gw_dup(key)) return;
    if (raw && rawLen > 6 && rawLen < (int)sizeof buf - 1 && (raw[0] == '<') && strstr(raw, "<event")) {
        memcpy(buf, raw, rawLen); buf[rawLen] = 0; n = rawLen;
    } else {
        n = gw_build(e, buf, sizeof buf);
        if (n <= 0) return;
    }
    if ((via == 'M' || via == 'R' || via == 'T') && streamState == 2) stream_send(buf, n);
    if ((via == 'S' || via == 'R' || via == 'T') && cfg.mesh) {
        if (!strncmp(e->type, "b-t-f", 5)) mesh_send_chat(buf, n); else mesh_send_sa(buf, n);
    }
    if ((via == 'S' || via == 'M') && radioOk) {          /* radio airtime: chat and alerts only */
        if (!strcmp(e->type, "b-t-f") && (!e->chatRoom[0] || !strcmp(e->chatRoom, ALLCHAT))) {
            char mid[24], txt[300];
            sprintf(mid, "g%08lx", key);
            _snprintf(txt, sizeof txt, "%s: %s", e->chatFrom, e->chatText);
            txt[sizeof txt - 1] = 0;
            radio_send_chat(mid, NULL, txt);
        } else if (!strncmp(e->type, "b-a-o-", 6)) {
            char who[48], *x;
            scopy(who, e->cs, sizeof who);
            x = strstr(who, "-Alert");
            if (x) *x = 0;
            radio_send_alert(e->linkUid[0] ? e->linkUid : e->uid, who, e->type, e->lat, e->lon);
        }
    }
    if ((via == 'S' || via == 'M' || via == 'R') && meshtOk) {   /* LoRa airtime: chat to all only */
        if (!strcmp(e->type, "b-t-f") && (!e->chatRoom[0] || !strcmp(e->chatRoom, ALLCHAT))) {
            char txt[300];
            _snprintf(txt, sizeof txt, "%s: %s", e->chatFrom, e->chatText);
            txt[sizeof txt - 1] = 0;
            mesht_send_chat(txt, NULL, NULL);
        }
    }
}
