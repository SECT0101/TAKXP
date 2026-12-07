/* TAK98 - overlay import: KML, KMZ, zip data packages, CoT/XML files. Portable. */
#include "portable.h"

/* raw DEFLATE from stb_image */
char *stbi_zlib_decode_noheader_malloc(const char *buffer, int len, int *outlen);

static unsigned rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned long rd32(const unsigned char *p)
{ return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24); }

static int ends_with(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf), i;
    if (b > a) return 0;
    for (i = 0; i < b; i++) {
        char c = s[a - b + i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != suf[i]) return 0;
    }
    return 1;
}

static const char *find_ci(const char *s, const char *end, const char *pat)
{
    size_t n = strlen(pat);
    for (; s + n <= end; s++) {
        size_t i;
        for (i = 0; i < n; i++) {
            char a = s[i], b = pat[i];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
        }
        if (i == n) return s;
    }
    return NULL;
}

/* find <tag ...>inner</tag> (tag may carry a kml: prefix) inside [s,end) */
static int elem(const char *s, const char *end, const char *tag, const char **in, const char **inEnd)
{
    char open[40], close[44];
    const char *p, *q, *gt;
    sprintf(open, "<%s", tag);
    sprintf(close, "</%s>", tag);
    p = s;
    while ((p = find_ci(p, end, open)) != NULL) {
        char c = p[strlen(open)];
        if (c == '>' || c == ' ' || c == '\t' || c == '\r' || c == '\n') break;
        p++;
    }
    if (!p) return 0;
    gt = memchr(p, '>', end - p);
    if (!gt) return 0;
    if (gt[-1] == '/') { *in = *inEnd = gt + 1; return 1; }
    q = find_ci(gt + 1, end, close);
    if (!q) return 0;
    *in = gt + 1;
    *inEnd = q;
    return 1;
}

static int parse_coords(const char *s, const char *e, double **out)
{
    int cap = 64, n = 0;
    double *pts = (double *)malloc(cap * 2 * sizeof(double));
    if (!pts) return 0;
    while (s < e) {
        char *nx;
        double lon, lat;
        while (s < e && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) s++;
        if (s >= e) break;
        lon = pdouble(s, &nx);
        if (nx == s || *nx != ',') break;
        s = nx + 1;
        lat = pdouble(s, &nx);
        if (nx == s) break;
        s = nx;
        if (s < e && *s == ',') { s++; pdouble(s, &nx); s = nx; }    /* altitude */
        if (n == cap) {
            double *np;
            cap *= 2;
            np = (double *)realloc(pts, cap * 2 * sizeof(double));
            if (!np) break;
            pts = np;
        }
        pts[n * 2] = lat;
        pts[n * 2 + 1] = lon;
        n++;
    }
    if (!n) { free(pts); return 0; }
    *out = pts;
    return n;
}

static unsigned long kml_color(const char *s, const char *e)
{
    /* KML colors are aabbggrr hex -> 0x00BBGGRR */
    const char *a, *b;
    char hex[16];
    int i = 0;
    if (!elem(s, e, "color", &a, &b)) return 0xFFFFFFFFUL;
    while (a < b && (*a == ' ' || *a == '\n' || *a == '\r' || *a == '\t')) a++;
    while (a < b && i < 8) hex[i++] = *a++;
    hex[i] = 0;
    if (i != 8) return 0xFFFFFFFFUL;
    return strtoul(hex + 2, NULL, 16) & 0xFFFFFFUL;
}

static int load_kml(const char *d, int n, ov_add_fn add, void *ctx)
{
    const char *s = d, *end = d + n, *pm, *pmEnd;
    int count = 0;
    while (elem(s, end, "Placemark", &pm, &pmEnd)) {
        OVITEM it;
        const char *a, *b, *ca, *cb;
        memset(&it, 0, sizeof it);
        it.color = kml_color(pm, pmEnd);
        if (elem(pm, pmEnd, "name", &a, &b)) {
            int i = 0;
            while (a < b && (*a == ' ' || *a == '\n' || *a == '\r' || *a == '\t')) a++;
            if (b - a > 9 && !strncmp(a, "<![CDATA[", 9)) { a += 9; if (b - a >= 3 && !strncmp(b - 3, "]]>", 3)) b -= 3; }
            while (a < b && i < (int)sizeof it.name - 1) it.name[i++] = *a++;
            while (i > 0 && (it.name[i - 1] == ' ' || it.name[i - 1] == '\n' || it.name[i - 1] == '\r')) i--;
            it.name[i] = 0;
            xunesc(it.name);
        }
        /* each geometry inside (handles MultiGeometry too) */
        {
            const char *g = pm;
            static const char *TAGS[3] = { "Point", "LineString", "Polygon" };
            for (;;) {
                const char *best = NULL, *x1, *x2;
                int kind = -1, k;
                for (k = 0; k < 3; k++) {
                    const char *q = g;
                    char open[16];
                    sprintf(open, "<%s", TAGS[k]);
                    while ((q = find_ci(q, pmEnd, open)) != NULL) {
                        char c = q[strlen(open)];
                        if (c == '>' || c == ' ' || c == '\t' || c == '\r' || c == '\n') break;
                        q++;
                    }
                    if (q && (!best || q < best)) { best = q; kind = k; }
                }
                if (!best || !elem(best, pmEnd, TAGS[kind], &x1, &x2)) break;
                g = x2 + 1;
                if (kind == OV_POLY) {
                    const char *ob, *obe;
                    if (elem(x1, x2, "outerBoundaryIs", &ob, &obe)) { x1 = ob; x2 = obe; }
                }
                if (elem(x1, x2, "coordinates", &ca, &cb)) {
                    OVITEM one = it;
                    one.kind = kind;
                    one.npts = parse_coords(ca, cb, &one.pts);
                    if (one.npts > 0) {
                        if (kind == OV_POINT) one.npts = 1;
                        add(ctx, &one);
                        free(one.pts);
                        count++;
                    }
                }
            }
        }
        s = pmEnd;
    }
    return count;
}

static int load_cot_text(const char *d, int n, ov_cot_fn cot, void *ctx)
{
    const char *s = d, *end = d + n;
    int count = 0;
    while (s < end) {
        const char *a = find_ci(s, end, "<event"), *b;
        char *x;
        if (!a) break;
        b = find_ci(a, end, "</event>");
        if (!b) break;
        b += 8;
        x = (char *)malloc(b - a + 1);
        if (!x) break;
        memcpy(x, a, b - a);
        x[b - a] = 0;
        cot(ctx, x);
        free(x);
        count++;
        s = b;
    }
    return count;
}

/* walk the central directory; cb returns nonzero to stop */
typedef int (*zip_walk_fn)(void *ctx, const char *name, unsigned method, unsigned long csize,
                           unsigned long usize, const unsigned char *data);
static int zip_walk(const unsigned char *d, int n, zip_walk_fn cb, void *ctx)
{
    long eocd = -1, i;
    unsigned long cdOff, cdCount, k, p;
    if (n < 22) return 0;
    for (i = n - 22; i >= 0 && i >= n - 65557; i--)
        if (rd32(d + i) == 0x06054b50UL) { eocd = i; break; }
    if (eocd < 0) return 0;
    cdCount = rd16(d + eocd + 10);
    cdOff = rd32(d + eocd + 16);
    p = cdOff;
    for (k = 0; k < cdCount; k++) {
        unsigned method, nameLen, extraLen, cmtLen, lnameLen, lextraLen;
        unsigned long csize, usize, lho, dataOff;
        char name[260];
        if (p + 46 > (unsigned long)n || rd32(d + p) != 0x02014b50UL) break;
        method = rd16(d + p + 10);
        csize = rd32(d + p + 20);
        usize = rd32(d + p + 24);
        nameLen = rd16(d + p + 28);
        extraLen = rd16(d + p + 30);
        cmtLen = rd16(d + p + 32);
        lho = rd32(d + p + 42);
        if (p + 46 + nameLen > (unsigned long)n) break;
        scopy(name, (const char *)d + p + 46, nameLen + 1 < sizeof name ? nameLen + 1 : sizeof name);
        p += 46 + nameLen + extraLen + cmtLen;
        if (lho + 30 > (unsigned long)n || rd32(d + lho) != 0x04034b50UL) continue;
        lnameLen = rd16(d + lho + 26);
        lextraLen = rd16(d + lho + 28);
        dataOff = lho + 30 + lnameLen + lextraLen;
        if (dataOff + csize > (unsigned long)n) continue;
        if (cb(ctx, name, method, csize, usize, d + dataOff)) return 1;
    }
    return 1;
}

static unsigned char *zip_inflate(unsigned method, unsigned long csize, const unsigned char *data, int *outLen)
{
    unsigned char *buf = NULL;
    int blen = 0;
    if (method == 0) {
        buf = (unsigned char *)malloc(csize + 1);
        if (buf) { memcpy(buf, data, csize); blen = (int)csize; }
    } else if (method == 8) {
        char *o = stbi_zlib_decode_noheader_malloc((const char *)data, (int)csize, &blen);
        if (o) { buf = (unsigned char *)realloc(o, blen + 1); if (!buf) free(o); }
    }
    if (buf) buf[blen] = 0;
    *outLen = blen;
    return buf;
}

int zip_is(const unsigned char *d, int n) { return n >= 4 && rd32(d) == 0x04034b50UL; }

typedef struct { zip_name_fn fn; void *ctx; } NAMESCTX;
static int names_cb(void *c, const char *name, unsigned m, unsigned long cs, unsigned long us, const unsigned char *d)
{ NAMESCTX *x = (NAMESCTX *)c; (void)m; (void)cs; (void)us; (void)d; return x->fn(x->ctx, name); }

int zip_names(const unsigned char *d, int n, zip_name_fn fn, void *ctx)
{
    NAMESCTX x;
    x.fn = fn; x.ctx = ctx;
    return zip_walk(d, n, names_cb, &x);
}

typedef struct { const char *want; int ci; unsigned char *out; int len; } GETCTX;
static int get_cb(void *c, const char *name, unsigned m, unsigned long cs, unsigned long us, const unsigned char *d)
{
    GETCTX *g = (GETCTX *)c;
    int match = g->ci ? (strlen(name) == strlen(g->want) && ends_with(name, g->want)) : !strcmp(name, g->want);
    (void)us;
    if (!match) return 0;
    g->out = zip_inflate(m, cs, d, &g->len);
    return 1;
}

unsigned char *zip_get(const unsigned char *d, int n, const char *name, int *outLen)
{
    GETCTX g;
    char low[260];
    int i;
    g.want = name; g.ci = 0; g.out = NULL; g.len = 0;
    zip_walk(d, n, get_cb, &g);
    if (!g.out) {
        for (i = 0; name[i] && i < 259; i++) low[i] = (name[i] >= 'A' && name[i] <= 'Z') ? name[i] + 32 : name[i];
        low[i] = 0;
        g.want = low; g.ci = 1;
        zip_walk(d, n, get_cb, &g);
    }
    *outLen = g.len;
    return g.out;
}

typedef struct { ov_add_fn add; ov_cot_fn cot; void *ctx; int depth, count; } LOADCTX;
static int load_zip(const unsigned char *d, int n, ov_add_fn add, ov_cot_fn cot, void *ctx, int depth);
static int load_cb(void *c, const char *name, unsigned m, unsigned long cs, unsigned long us, const unsigned char *d)
{
    LOADCTX *L = (LOADCTX *)c;
    unsigned char *buf;
    int blen;
    (void)us;
    if (!(ends_with(name, ".kml") || ends_with(name, ".cot") || ends_with(name, ".xml") ||
          (ends_with(name, ".zip") && L->depth == 0)))
        return 0;
    if (ends_with(name, "manifest.xml") || ends_with(name, "iconset.xml")) return 0;
    buf = zip_inflate(m, cs, d, &blen);
    if (!buf) return 0;
    if (ends_with(name, ".kml")) L->count += load_kml((char *)buf, blen, L->add, L->ctx);
    else if (ends_with(name, ".zip")) L->count += load_zip(buf, blen, L->add, L->cot, L->ctx, L->depth + 1);
    else L->count += load_cot_text((char *)buf, blen, L->cot, L->ctx);
    free(buf);
    return 0;
}

static int load_zip(const unsigned char *d, int n, ov_add_fn add, ov_cot_fn cot, void *ctx, int depth)
{
    LOADCTX L;
    L.add = add; L.cot = cot; L.ctx = ctx; L.depth = depth; L.count = 0;
    zip_walk(d, n, load_cb, &L);
    return L.count;
}

int ov_load_buffer(const char *name, const unsigned char *d, int n, ov_add_fn add, ov_cot_fn cot, void *ctx)
{
    if (n >= 4 && rd32(d) == 0x04034b50UL) return load_zip(d, n, add, cot, ctx, 0);
    if (find_ci((const char *)d, (const char *)d + n, "<kml") ||
        find_ci((const char *)d, (const char *)d + n, "<Placemark"))
        return load_kml((const char *)d, n, add, ctx);
    if (find_ci((const char *)d, (const char *)d + n, "<event"))
        return load_cot_text((const char *)d, n, cot, ctx);
    (void)name;
    return 0;
}
