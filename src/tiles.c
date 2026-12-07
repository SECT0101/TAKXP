/* TAK98 - map tiles: memory cache, disk cache (TILES\layer\z\x\y.T), loader + bulk threads */
#include "takxp.h"

unsigned char *stbi_load_from_memory(const unsigned char *b, int len, int *x, int *y, int *comp, int req);
void stbi_image_free(void *p);

/* 0 topo, 1 imagery, 2 none (grid), 3 shaded relief, 4 hydrography overlay (transparent PNG) */
static const char *LAYERS[] = { "USGSTopo", "USGSImageryOnly", "None", "USGSShadedReliefOnly", "USGSHydroCached" };
#define NLAYERS 5
#define DIRECT_FMT "https://basemap.nationalmap.gov/arcgis/rest/services/%s/MapServer/tile/%d/%d/%d"

const char *layer_name(int l) { return (l >= 0 && l < NLAYERS) ? LAYERS[l] : "None"; }
static int is_alpha(int l) { return l == LAYER_HYDRO; }

typedef struct { int layer, z, x, y; } TKEY;
typedef struct { TKEY k; int status; unsigned char *bgr; } TILEMSG;   /* status 0 ok, 1 missing, 2 failed */

/* ---------- main-thread cache ---------- */
#define CACHE_N 64
typedef struct { TKEY k; HBITMAP bmp; int missing; DWORD used, failedAt; int used_ok; void *bits; } CENTRY;
static CENTRY cache[CACHE_N];
static int cacheInit;

/* ---------- request queue (shared) ---------- */
#define QMAX 160
static CRITICAL_SECTION qcs;
static TKEY queue[QMAX];
static int qn;
static TKEY inflight;
static int inflightOn;
static HANDLE qEvent, hLoader, hBulk;
static volatile int running, bulkRun;
static char tileErr[96];
static volatile long loading;

/* snapshot of settings for worker threads */
static CRITICAL_SECTION ccs;
static int tMode;                       /* 0 direct, 1 proxy, 2 offline */
static char tProxy[256];

/* bulk */
static double bN, bS, bW, bE;
static int bZ0, bZ1, bLayer, bHydro;
static volatile long bDone, bTotal, bFailed;
static int *bList;                      /* list mode (tiles along a route): z,x,y triples */
static long bListN;

static int keq(const TKEY *a, const TKEY *b)
{ return a->layer == b->layer && a->z == b->z && a->x == b->x && a->y == b->y; }

static void tile_dir(const TKEY *k, char *path, int mk)
{
    char p[MAX_PATH * 2];
    sprintf(p, "%sTILES", exeDir);
    if (mk) CreateDirectoryA(p, NULL);
    sprintf(p + strlen(p), "\\%s", layer_name(k->layer));
    if (mk) CreateDirectoryA(p, NULL);
    sprintf(p + strlen(p), "\\%d", k->z);
    if (mk) CreateDirectoryA(p, NULL);
    sprintf(p + strlen(p), "\\%d", k->x);
    if (mk) CreateDirectoryA(p, NULL);
    strcpy(path, p);
}

static int file_exists(const char *p) { return GetFileAttributesA(p) != 0xFFFFFFFF; }

static int write_file(const char *p, const void *d, int n)
{
    HANDLE h = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD w = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (n) WriteFile(h, d, n, &w, NULL);
    CloseHandle(h);
    return (int)w == n;
}

static void build_url(const TKEY *k, int mode, const char *proxy, char *url)
{
    if (mode == 1 && proxy[0]) {
        /* template with {layer} {z} {x} {y} */
        const char *s = proxy;
        char *o = url;
        while (*s && o - url < 400) {
            if (!strncmp(s, "{layer}", 7)) { o += sprintf(o, "%s", layer_name(k->layer)); s += 7; }
            else if (!strncmp(s, "{z}", 3)) { o += sprintf(o, "%d", k->z); s += 3; }
            else if (!strncmp(s, "{x}", 3)) { o += sprintf(o, "%d", k->x); s += 3; }
            else if (!strncmp(s, "{y}", 3)) { o += sprintf(o, "%d", k->y); s += 3; }
            else *o++ = *s++;
        }
        *o = 0;
    } else sprintf(url, DIRECT_FMT, layer_name(k->layer), k->z, k->y, k->x);
}

/* one HTTP fetcher per thread, keeps the connection alive */
typedef struct { CONN *c; char host[128]; int port, tls; } FETCHER;

static int fetch(FETCHER *f, const char *url, unsigned char **body, int *blen, char *err)
{
    char host[128], path[400];
    int tls, port, st, ka, attempt;
    if (!url_split(url, &tls, host, sizeof host, &port, path, sizeof path)) { strcpy(err, "bad tile URL"); return -1; }
    for (attempt = 0; attempt < 2; attempt++) {
        if (f->c && (strcmp(f->host, host) || f->port != port || f->tls != tls)) { conn_close(f->c); f->c = NULL; }
        if (!f->c) {
            CONNOPT o;
            memset(&o, 0, sizeof o);
            o.tls = tls;
            o.verifyName = 1;
            o.connectTimeoutMs = 15000;
            f->c = conn_open(host, port, &o, err, 96);
            if (!f->c) return -1;
            scopy(f->host, host, sizeof f->host);
            f->port = port; f->tls = tls;
        }
        st = http_get(f->c, host, path, body, blen, &ka);
        if (st < 0) {                                   /* stale keep-alive: retry once */
            conn_close(f->c); f->c = NULL;
            strcpy(err, "connection lost");
            continue;
        }
        if (!ka) { conn_close(f->c); f->c = NULL; }
        return st;
    }
    return -1;
}

static void post_tile(const TKEY *k, int status, unsigned char *bgr)
{
    TILEMSG *m = (TILEMSG *)malloc(sizeof *m);
    if (!m) { free(bgr); return; }
    m->k = *k; m->status = status; m->bgr = bgr;
    if (!PostMessageA(hMain, WM_TILE_READY, 0, (LPARAM)m)) { free(bgr); free(m); }
}

/* premultiplied BGRA (0xAARRGGBB in memory order B,G,R,A) for overlay tiles */
static unsigned char *decode_pbgra(const unsigned char *d, int n)
{
    int w, h, c, i;
    unsigned char *px = stbi_load_from_memory(d, n, &w, &h, &c, 4), *out;
    if (!px) return NULL;
    if (w != 256 || h != 256) { stbi_image_free(px); return NULL; }
    out = (unsigned char *)malloc(256 * 256 * 4);
    if (out) for (i = 0; i < 256 * 256; i++) {
        unsigned a = px[i * 4 + 3];
        out[i * 4] = (unsigned char)(px[i * 4 + 2] * a / 255);
        out[i * 4 + 1] = (unsigned char)(px[i * 4 + 1] * a / 255);
        out[i * 4 + 2] = (unsigned char)(px[i * 4] * a / 255);
        out[i * 4 + 3] = (unsigned char)a;
    }
    stbi_image_free(px);
    return out;
}

static unsigned char *decode_bgr(const unsigned char *d, int n)
{
    int w, h, c, i;
    unsigned char *px = stbi_load_from_memory(d, n, &w, &h, &c, 3), *out;
    if (!px) return NULL;
    if (w != 256 || h != 256) { stbi_image_free(px); return NULL; }
    out = (unsigned char *)malloc(256 * 256 * 3);
    if (out) for (i = 0; i < 256 * 256; i++) {
        out[i * 3] = px[i * 3 + 2]; out[i * 3 + 1] = px[i * 3 + 1]; out[i * 3 + 2] = px[i * 3];
    }
    stbi_image_free(px);
    return out;
}

static DWORD WINAPI loader_thread(LPVOID p)
{
    FETCHER f;
    (void)p;
    memset(&f, 0, sizeof f);
    while (running) {
        TKEY k;
        int have = 0, mode;
        char proxy[256], dir[MAX_PATH * 2], file[MAX_PATH * 2 + 32], url[420], err[96];
        WaitForSingleObject(qEvent, 1000);
        for (;;) {
            if (!running) break;
            EnterCriticalSection(&qcs);
            if (qn > 0) { k = queue[--qn]; inflight = k; inflightOn = 1; have = 1; }
            else { inflightOn = 0; have = 0; }
            LeaveCriticalSection(&qcs);
            if (!have) break;
            EnterCriticalSection(&ccs);
            mode = tMode; strcpy(proxy, tProxy);
            LeaveCriticalSection(&ccs);
            tile_dir(&k, dir, 0);
            sprintf(file, "%s\\%d.T", dir, k.y);
            {
                int len;
                unsigned char *d = read_file(file, &len);
                if (d) {
                    unsigned char *bgr = is_alpha(k.layer) ? decode_pbgra(d, len) : decode_bgr(d, len);
                    free(d);
                    if (bgr) { post_tile(&k, 0, bgr); continue; }
                }
            }
            sprintf(file, "%s\\%d.NO", dir, k.y);
            if (file_exists(file)) { post_tile(&k, 1, NULL); continue; }
            if (mode == 2) { post_tile(&k, 2, NULL); continue; }
            build_url(&k, mode, proxy, url);
            InterlockedIncrement((LONG *)&loading);
            {
                unsigned char *body = NULL;
                int blen = 0, st = fetch(&f, url, &body, &blen, err);
                InterlockedDecrement((LONG *)&loading);
                if (st == 200 && body) {
                    unsigned char *bgr = is_alpha(k.layer) ? decode_pbgra(body, blen) : decode_bgr(body, blen);
                    if (bgr) {
                        tile_dir(&k, dir, 1);
                        sprintf(file, "%s\\%d.T", dir, k.y);
                        write_file(file, body, blen);
                        tileErr[0] = 0;
                        post_tile(&k, 0, bgr);
                    } else post_tile(&k, 1, NULL);
                } else if (st == 404 || st == 400) {
                    tile_dir(&k, dir, 1);
                    sprintf(file, "%s\\%d.NO", dir, k.y);
                    write_file(file, "", 0);
                    post_tile(&k, 1, NULL);
                } else {
                    if (st > 0) sprintf(tileErr, "HTTP %d", st); else scopy(tileErr, err, sizeof tileErr);
                    post_tile(&k, 2, NULL);
                }
                free(body);
            }
        }
    }
    if (f.c) conn_close(f.c);
    return 0;
}

static void lonlat_tile(double lat, double lon, int z, int *tx, int *ty)
{
    double wx, wy;
    int max = (1 << z) - 1;
    merc_world(lat, lon, z, &wx, &wy);
    *tx = (int)(wx / 256); *ty = (int)(wy / 256);
    if (*tx < 0) *tx = 0;
    if (*tx > max) *tx = max;
    if (*ty < 0) *ty = 0;
    if (*ty > max) *ty = max;
}

long bulk_count(double n, double s, double w, double e, int z0, int z1)
{
    long t = 0;
    int z;
    for (z = z0; z <= z1; z++) {
        int x0, y0, x1, y1;
        lonlat_tile(n, w, z, &x0, &y0);
        lonlat_tile(s, e, z, &x1, &y1);
        t += (long)(x1 - x0 + 1) * (long)(y1 - y0 + 1);
        if (t > 10000000L) break;
    }
    return t;
}

static void bulk_one(FETCHER *f, int mode, const char *proxy, int layer, int z, int x, int y)
{
    TKEY k;
    char dir[MAX_PATH * 2], file[MAX_PATH * 2 + 32], url[420], err[96];
    k.layer = layer; k.z = z; k.x = x; k.y = y;
    tile_dir(&k, dir, 0);
    sprintf(file, "%s\\%d.T", dir, y);
    if (file_exists(file)) return;
    sprintf(file, "%s\\%d.NO", dir, y);
    if (!file_exists(file)) {
        unsigned char *body = NULL;
        int blen = 0, st;
        build_url(&k, mode, proxy, url);
        st = fetch(f, url, &body, &blen, err);
        tile_dir(&k, dir, 1);
        if (st == 200 && body && blen > 0) {
            sprintf(file, "%s\\%d.T", dir, y);
            write_file(file, body, blen);
        } else if (st == 404 || st == 400) {
            sprintf(file, "%s\\%d.NO", dir, y);
            write_file(file, "", 0);
        } else {
            InterlockedIncrement((LONG *)&bFailed);
            if (st < 0) Sleep(2000);
        }
        free(body);
    }
}

static DWORD WINAPI bulk_thread(LPVOID p)
{
    FETCHER f;
    int z, mode;
    char proxy[256];
    (void)p;
    memset(&f, 0, sizeof f);
    EnterCriticalSection(&ccs);
    mode = tMode; strcpy(proxy, tProxy);
    LeaveCriticalSection(&ccs);
    {
    int pass;
    if (bList) {
        long i;
        for (pass = 0; pass < (bHydro ? 2 : 1) && bulkRun; pass++)
            for (i = 0; i < bListN && bulkRun; i++) {
                bulk_one(&f, mode, proxy, pass ? LAYER_HYDRO : bLayer, bList[i * 3], bList[i * 3 + 1], bList[i * 3 + 2]);
                InterlockedIncrement((LONG *)&bDone);
                if ((bDone & 15) == 0) PostMessageA(hMain, WM_BULK_STATE, 0, 0);
            }
    } else
    for (pass = 0; pass < (bHydro ? 2 : 1) && bulkRun; pass++)
    for (z = bZ0; z <= bZ1 && bulkRun; z++) {
        int x0, y0, x1, y1, x, y;
        lonlat_tile(bN, bW, z, &x0, &y0);
        lonlat_tile(bS, bE, z, &x1, &y1);
        for (x = x0; x <= x1 && bulkRun; x++) {
            for (y = y0; y <= y1 && bulkRun; y++) {
                bulk_one(&f, mode, proxy, pass ? LAYER_HYDRO : bLayer, z, x, y);
                InterlockedIncrement((LONG *)&bDone);
                if ((bDone & 15) == 0) PostMessageA(hMain, WM_BULK_STATE, 0, 0);
            }
        }
    }
    }
    if (f.c) conn_close(f.c);
    bulkRun = 0;
    PostMessageA(hMain, WM_BULK_STATE, 1, 0);
    return 0;
}

/* tiles along a route: list = z,x,y triples (malloc'd; tiles.c frees it) */
int bulk_start_list(int layer, int *list, long n)
{
    DWORD id;
    if (bulkRun) { free(list); return 0; }
    free(bList);
    bList = list; bListN = n; bLayer = layer;
    bDone = 0; bFailed = 0;
    bHydro = cfg.hydro && layer != LAYER_HYDRO;
    bTotal = n * (bHydro ? 2 : 1);
    bulkRun = 1;
    if (hBulk) CloseHandle(hBulk);
    hBulk = CreateThread(NULL, 0, bulk_thread, NULL, 0, &id);
    if (!hBulk) { bulkRun = 0; return 0; }
    SetThreadPriority(hBulk, THREAD_PRIORITY_BELOW_NORMAL);
    return 1;
}

int bulk_start(int layer, double n, double s, double w, double e, int z0, int z1)
{
    DWORD id;
    if (bulkRun) return 0;
    free(bList); bList = NULL; bListN = 0;
    bN = n; bS = s; bW = w; bE = e; bZ0 = z0; bZ1 = z1; bLayer = layer;
    bDone = 0; bFailed = 0;
    bHydro = cfg.hydro && layer != LAYER_HYDRO;
    bTotal = bulk_count(n, s, w, e, z0, z1) * (bHydro ? 2 : 1);
    bulkRun = 1;
    if (hBulk) CloseHandle(hBulk);
    hBulk = CreateThread(NULL, 0, bulk_thread, NULL, 0, &id);
    if (!hBulk) { bulkRun = 0; return 0; }
    SetThreadPriority(hBulk, THREAD_PRIORITY_BELOW_NORMAL);
    return 1;
}

void bulk_cancel(void) { bulkRun = 0; }

void tiles_config_changed(void)
{
    int i;
    EnterCriticalSection(&ccs);
    tMode = cfg.tileMode;
    scopy(tProxy, cfg.proxyUrl, sizeof tProxy);
    LeaveCriticalSection(&ccs);
    /* forget failures so tiles are retried with the new settings */
    for (i = 0; i < CACHE_N; i++)
        if (!cache[i].bmp && !cache[i].missing) cache[i].used = 0, cache[i].k.z = -1;
    tileErr[0] = 0;
}

void tiles_start(void)
{
    DWORD id;
    if (!cacheInit) {
        int i;
        InitializeCriticalSection(&qcs);
        InitializeCriticalSection(&ccs);
        for (i = 0; i < CACHE_N; i++) cache[i].k.z = -1;
        cacheInit = 1;
    }
    tiles_config_changed();
    qEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    running = 1;
    hLoader = CreateThread(NULL, 0, loader_thread, NULL, 0, &id);
}

void tiles_stop(void)
{
    running = 0;
    bulkRun = 0;
    if (qEvent) SetEvent(qEvent);
    if (hLoader) { WaitForSingleObject(hLoader, 2000); CloseHandle(hLoader); hLoader = NULL; }
    if (hBulk) { WaitForSingleObject(hBulk, 2000); CloseHandle(hBulk); hBulk = NULL; }
}

static CENTRY *cache_find(const TKEY *k)
{
    int i;
    for (i = 0; i < CACHE_N; i++) if (cache[i].k.z >= 0 && keq(&cache[i].k, k)) return &cache[i];
    return NULL;
}

static CENTRY *cache_slot(void)
{
    int i, best = 0;
    for (i = 0; i < CACHE_N; i++) {
        if (cache[i].k.z < 0) return &cache[i];
        if ((long)(cache[i].used - cache[best].used) < 0) best = i;
    }
    if (cache[best].bmp) DeleteObject(cache[best].bmp);
    cache[best].bmp = NULL;
    cache[best].bits = NULL;
    cache[best].missing = 0;
    cache[best].k.z = -1;
    return &cache[best];
}

void tiles_on_ready(LPARAM lp)
{
    TILEMSG *m = (TILEMSG *)lp;
    CENTRY *e = cache_find(&m->k);
    if (!e) { e = cache_slot(); e->k = m->k; }
    e->used = GetTickCount();
    if (m->status == 0 && m->bgr) {
        BITMAPINFO bi;
        void *bits = NULL;
        HBITMAP b;
        memset(&bi, 0, sizeof bi);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = 256;
        bi.bmiHeader.biHeight = -256;            /* top-down */
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = is_alpha(m->k.layer) ? 32 : 24;
        bi.bmiHeader.biCompression = BI_RGB;
        b = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (b && bits) {
            memcpy(bits, m->bgr, 256 * 256 * (is_alpha(m->k.layer) ? 4 : 3));
            GdiFlush();
            if (e->bmp) DeleteObject(e->bmp);
            e->bmp = b; e->bits = bits; e->missing = 0;
        }
    } else if (m->status == 1) {
        e->missing = 1;
    } else {
        e->failedAt = GetTickCount();
    }
    free(m->bgr);
    free(m);
    map_invalidate();
}

/* request visible tiles: newest requests are served first */
HBITMAP tile_get(int layer, int z, int x, int y, int request)
{
    TKEY k;
    CENTRY *e;
    int i;
    k.layer = layer; k.z = z; k.x = x; k.y = y;
    e = cache_find(&k);
    if (e) {
        e->used = GetTickCount();
        if (e->bmp || e->missing) return e->bmp;
        if (GetTickCount() - e->failedAt < 30000) return NULL;   /* retry failed tiles after 30 s */
    }
    if (!request || !running) return NULL;
    EnterCriticalSection(&qcs);
    if (inflightOn && keq(&inflight, &k)) { LeaveCriticalSection(&qcs); return NULL; }
    for (i = 0; i < qn; i++) if (keq(&queue[i], &k)) break;
    if (i < qn) {                       /* move to the top */
        memmove(&queue[i], &queue[i + 1], (qn - i - 1) * sizeof(TKEY));
        queue[qn - 1] = k;
    } else {
        if (qn == QMAX) { memmove(queue, queue + 1, (QMAX - 1) * sizeof(TKEY)); qn--; }
        queue[qn++] = k;
    }
    LeaveCriticalSection(&qcs);
    SetEvent(qEvent);
    return NULL;
}

void tiles_status(char *out)
{
    int q;
    if (!cacheInit) { strcpy(out, ""); return; }
    EnterCriticalSection(&qcs);
    q = qn + (inflightOn ? 1 : 0);
    LeaveCriticalSection(&qcs);
    if (bulkRun || (bTotal && bDone < bTotal && bDone))
        sprintf(out, "Area download %ld/%ld%s", bDone, bTotal, bulkRun ? "" : " (stopped)");
    else if (cfg.layer == 2) strcpy(out, "Map: grid only");
    else if (cfg.tileMode == 2) strcpy(out, "Map: offline cache");
    else if (tileErr[0]) sprintf(out, "Map: %.60s", tileErr);
    else if (q) sprintf(out, "Map: loading %d", q);
    else strcpy(out, "Map: ready");
}

const unsigned long *tile_get_px(int layer, int z, int x, int y, int request)
{
    HBITMAP b = tile_get(layer, z, x, y, request);
    TKEY k;
    CENTRY *e;
    if (!b) return NULL;
    k.layer = layer; k.z = z; k.x = x; k.y = y;
    e = cache_find(&k);
    return e ? (const unsigned long *)e->bits : NULL;
}

/* public bulk progress */
long bulk_done(void) { return bDone; }
long bulk_total(void) { return bTotal; }
long bulk_failed(void) { return bFailed; }
int bulk_running(void) { return bulkRun; }
