/* TAK98 / DOS TAK - routing core (portable):
   - online road directions from an OSRM server (JSON + encoded polyline)
   - offline road directions from ROADS\*.RDS files (A* over a road graph)
   - road data from OpenStreetMap through the Overpass API, written as .RDS
   - turn instructions, following a route, TAK routes (b-m-r) */
#include "portable.h"
#include "route.h"

#ifndef PI
#define PI 3.14159265358979323846
#endif
#define DEG (PI / 180.0)

/* ======================================================================= */
/* small helpers                                                            */
/* ======================================================================= */
static double hav_m(double la1, double lo1, double la2, double lo2)
{
    double a = sin((la2 - la1) * DEG / 2), b = sin((lo2 - lo1) * DEG / 2);
    double h = a * a + cos(la1 * DEG) * cos(la2 * DEG) * b * b;
    if (h > 1) h = 1;
    return 2.0 * 6371008.8 * atan2(sqrt(h), sqrt(1 - h));
}

static double bearing(double la1, double lo1, double la2, double lo2)
{
    double y = sin((lo2 - lo1) * DEG) * cos(la2 * DEG);
    double x = cos(la1 * DEG) * sin(la2 * DEG) - sin(la1 * DEG) * cos(la2 * DEG) * cos((lo2 - lo1) * DEG);
    double b = atan2(y, x) / DEG;
    return b < 0 ? b + 360 : b;
}

static const char *COMPASS[] = { "north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest" };

void route_free(ROUTE *r)
{
    free(r->pts); free(r->steps); free(r->wp); free(r->cum);
    memset(r, 0, sizeof *r);
}

static int add_pt(ROUTE *r, double la, double lo)
{
    if (r->npts && fabs(r->pts[(r->npts - 1) * 2] - la) < 1e-7 && fabs(r->pts[(r->npts - 1) * 2 + 1] - lo) < 1e-7) return 1;
    if (r->npts == r->capPts) {
        int c = r->capPts ? r->capPts * 2 : 256;
        double *n = (double *)realloc(r->pts, c * 2 * sizeof(double));
        if (!n) return 0;
        r->pts = n; r->capPts = c;
    }
    r->pts[r->npts * 2] = la; r->pts[r->npts * 2 + 1] = lo;
    r->npts++;
    return 1;
}

static RTSTEP *add_step(ROUTE *r)
{
    if (r->nsteps == r->capSteps) {
        int c = r->capSteps ? r->capSteps * 2 : 32;
        RTSTEP *n = (RTSTEP *)realloc(r->steps, c * sizeof(RTSTEP));
        if (!n) return NULL;
        r->steps = n; r->capSteps = c;
    }
    memset(&r->steps[r->nsteps], 0, sizeof(RTSTEP));
    return &r->steps[r->nsteps++];
}

/* cumulative distance along the line, and each step's position on it */
static void route_index(ROUTE *r)
{
    int i, k = 0;
    free(r->cum);
    r->cum = (double *)malloc((r->npts ? r->npts : 1) * sizeof(double));
    if (!r->cum) return;
    r->cum[0] = 0;
    for (i = 1; i < r->npts; i++)
        r->cum[i] = r->cum[i - 1] + hav_m(r->pts[(i - 1) * 2], r->pts[(i - 1) * 2 + 1], r->pts[i * 2], r->pts[i * 2 + 1]);
    r->totalM = r->npts ? r->cum[r->npts - 1] : 0;
    for (i = 0; i < r->nsteps; i++) {       /* steps are in order: search forward */
        int best = k;
        double bd = 1e18;
        int j;
        for (j = k; j < r->npts; j++) {
            double d = hav_m(r->pts[j * 2], r->pts[j * 2 + 1], r->steps[i].lat, r->steps[i].lon);
            if (d < bd) { bd = d; best = j; }
            if (bd < 1 && d > 500) break;
        }
        r->steps[i].at = r->cum ? r->cum[best] : 0;
        k = best;
    }
}

/* "Turn left onto Main Street" and its arrow from a turn angle (-180..180, + = right) */
static int turn_code(double ang)
{
    double a = fabs(ang);
    int s = ang < 0 ? -1 : 1;
    if (a < 20) return RT_STRAIGHT;
    if (a < 50) return s * RT_SLIGHT;
    if (a < 130) return s * RT_TURN;
    if (a < 165) return s * RT_SHARP;
    return RT_UTURN;
}

static void turn_text(int code, const char *road, char *out, int n)
{
    const char *verb;
    char onto[80];
    if (road && road[0]) _snprintf(onto, sizeof onto, " onto %.60s", road); else onto[0] = 0;
    onto[sizeof onto - 1] = 0;
    switch (code) {
    case RT_STRAIGHT: verb = "Continue"; break;
    case RT_SLIGHT: verb = "Bear right"; break;
    case -RT_SLIGHT: verb = "Bear left"; break;
    case RT_TURN: verb = "Turn right"; break;
    case -RT_TURN: verb = "Turn left"; break;
    case RT_SHARP: verb = "Sharp right"; break;
    case -RT_SHARP: verb = "Sharp left"; break;
    case RT_UTURN: verb = "Make a U-turn"; break;
    default: verb = "Continue"; break;
    }
    _snprintf(out, n, "%s%s", verb, onto);
    out[n - 1] = 0;
}

/* ======================================================================= */
/* encoded polyline (precision 5)                                           */
/* ======================================================================= */
static int poly_decode(const char *s, const char *end, ROUTE *r)
{
    long lat = 0, lon = 0;
    while (s < end && *s != '"') {
        long v[2];
        int k;
        for (k = 0; k < 2; k++) {
            long res = 0;
            int shift = 0, b;
            do {
                if (s >= end || *s == '"') return 0;
                if (*s == '\\') { s++; if (s >= end) return 0; }     /* JSON escapes "\\" */
                b = *s++ - 63;
                res |= (long)(b & 0x1f) << shift;
                shift += 5;
            } while (b >= 0x20 && shift < 32);
            v[k] = (res & 1) ? ~(res >> 1) : (res >> 1);
        }
        lat += v[0]; lon += v[1];
        if (!add_pt(r, lat / 1e5, lon / 1e5)) return 0;
    }
    return 1;
}

/* ======================================================================= */
/* tiny JSON reader                                                         */
/* ======================================================================= */
static const char *j_ws(const char *p, const char *e) { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; return p; }

static const char *j_skipstr(const char *p, const char *e)
{
    p++;
    while (p < e && *p != '"') { if (*p == '\\') p++; p++; }
    return p < e ? p + 1 : e;
}

/* end of the value starting at p (object, array, string, number, literal) */
static const char *j_end(const char *p, const char *e)
{
    int depth = 0;
    p = j_ws(p, e);
    if (p >= e) return e;
    if (*p == '"') return j_skipstr(p, e);
    if (*p != '{' && *p != '[') { while (p < e && *p != ',' && *p != '}' && *p != ']') p++; return p; }
    while (p < e) {
        if (*p == '"') { p = j_skipstr(p, e); continue; }
        if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') { if (--depth == 0) return p + 1; }
        p++;
    }
    return e;
}

/* value of "key" directly inside the object [o, oe) */
static const char *j_key(const char *o, const char *oe, const char *key)
{
    size_t kl = strlen(key);
    const char *p = j_ws(o, oe);
    if (p >= oe || *p != '{') return NULL;
    p++;
    for (;;) {
        const char *ks, *ke;
        p = j_ws(p, oe);
        if (p >= oe || *p != '"') return NULL;
        ks = p + 1;
        p = j_skipstr(p, oe);
        ke = p - 1;
        p = j_ws(p, oe);
        if (p >= oe || *p != ':') return NULL;
        p = j_ws(p + 1, oe);
        if ((size_t)(ke - ks) == kl && !strncmp(ks, key, kl)) return p;
        p = j_end(p, oe);
        p = j_ws(p, oe);
        if (p < oe && *p == ',') p++; else return NULL;
    }
}

static double j_num(const char *v, double def) { return v && (*v == '-' || (*v >= '0' && *v <= '9')) ? atof(v) : def; }

static void j_str(const char *v, const char *e, char *out, int n)
{
    int i = 0;
    out[0] = 0;
    if (!v || *v != '"') return;
    v++;
    while (v < e && *v != '"' && i < n - 1) {
        if (*v == '\\' && v + 1 < e) {
            v++;
            if (*v == 'u' && v + 4 < e) {                /* \uXXXX -> Latin-1, else ? */
                char hx[5];
                unsigned c;
                memcpy(hx, v + 1, 4); hx[4] = 0;
                c = (unsigned)strtol(hx, NULL, 16);
                out[i++] = c < 256 ? (char)c : '?';
                v += 5;
                continue;
            }
            out[i++] = *v == 'n' ? ' ' : *v;
            v++;
            continue;
        }
        out[i++] = *v++;
    }
    out[i] = 0;
}

/* iterate an array: first element / next element */
static const char *j_first(const char *a, const char *e)
{
    a = j_ws(a, e);
    if (a >= e || *a != '[') return NULL;
    a = j_ws(a + 1, e);
    return (a < e && *a != ']') ? a : NULL;
}
static const char *j_next(const char *v, const char *e)
{
    v = j_ws(j_end(v, e), e);
    if (v < e && *v == ',') return j_ws(v + 1, e);
    return NULL;
}

/* ======================================================================= */
/* online: OSRM                                                             */
/* ======================================================================= */
void osrm_path(char *out, int n, double la1, double lo1, double la2, double lo2)
{
    _snprintf(out, n, "/route/v1/driving/%.6f,%.6f;%.6f,%.6f?overview=full&geometries=polyline&steps=true&alternatives=false",
              lo1, la1, lo2, la2);
    out[n - 1] = 0;
}

static int osrm_code(const char *type, const char *mod)
{
    if (!strcmp(mod, "uturn")) return RT_UTURN;
    if (!strcmp(mod, "sharp right")) return RT_SHARP;
    if (!strcmp(mod, "right")) return RT_TURN;
    if (!strcmp(mod, "slight right")) return RT_SLIGHT;
    if (!strcmp(mod, "sharp left")) return -RT_SHARP;
    if (!strcmp(mod, "left")) return -RT_TURN;
    if (!strcmp(mod, "slight left")) return -RT_SLIGHT;
    (void)type;
    return RT_STRAIGHT;
}

static void osrm_text(const char *type, const char *mod, const char *road, int exitN, double bearingAfter, char *out, int n)
{
    char onto[80], side[24];
    int code = osrm_code(type, mod);
    if (road[0]) _snprintf(onto, sizeof onto, " onto %.60s", road); else onto[0] = 0;
    onto[sizeof onto - 1] = 0;
    strcpy(side, strstr(mod, "left") ? "left" : strstr(mod, "right") ? "right" : "");
    if (!strcmp(type, "depart")) _snprintf(out, n, "Head %s%s%.60s", COMPASS[((int)((bearingAfter + 22.5) / 45)) & 7], road[0] ? " on " : "", road);
    else if (!strcmp(type, "arrive")) _snprintf(out, n, "Arrive at the destination%s%s", side[0] ? " on the " : "", side);
    else if (!strcmp(type, "roundabout") || !strcmp(type, "rotary")) {
        if (exitN > 0) _snprintf(out, n, "At the roundabout take exit %d%s", exitN, onto);
        else _snprintf(out, n, "Enter the roundabout%s", onto);
    } else if (!strcmp(type, "exit roundabout") || !strcmp(type, "exit rotary")) _snprintf(out, n, "Exit the roundabout%s", onto);
    else if (!strcmp(type, "merge")) _snprintf(out, n, "Merge%s%s%s", side[0] ? " " : "", side, onto);
    else if (!strcmp(type, "on ramp")) _snprintf(out, n, "Take the ramp%s%s%s", side[0] ? " on the " : "", side, onto);
    else if (!strcmp(type, "off ramp")) _snprintf(out, n, "Take the exit%s%s%s", side[0] ? " on the " : "", side, onto);
    else if (!strcmp(type, "fork")) _snprintf(out, n, "Keep %s at the fork%s", side[0] ? side : "straight", onto);
    else if (!strcmp(type, "end of road")) _snprintf(out, n, "At the end of the road turn %s%s", side[0] ? side : "", onto);
    else if (!strcmp(type, "new name") || !strcmp(type, "continue")) {
        if (code == RT_STRAIGHT) _snprintf(out, n, "Continue%s", onto);
        else turn_text(code, road, out, n);
    } else turn_text(code, road, out, n);
    out[n - 1] = 0;
}

/* parse an OSRM /route answer into r (road route). 1 = ok */
int osrm_parse(const char *json, ROUTE *r, char *err, int errn)
{
    const char *e = json + strlen(json), *v, *routes, *rt, *legs, *leg;
    char code[32];
    v = j_key(json, e, "code");
    j_str(v, e, code, sizeof code);
    if (strcmp(code, "Ok")) {
        char msg[120];
        j_str(j_key(json, e, "message"), e, msg, sizeof msg);
        _snprintf(err, errn, "routing server: %s %s", code[0] ? code : "no answer", msg);
        err[errn - 1] = 0;
        return 0;
    }
    routes = j_key(json, e, "routes");
    rt = routes ? j_first(routes, e) : NULL;
    if (!rt) { scopy(err, "routing server found no route", errn); return 0; }
    {
        const char *re = j_end(rt, e), *g = j_key(rt, re, "geometry");
        if (!g || *g != '"' || !poly_decode(g + 1, re, r)) { scopy(err, "could not read the route shape", errn); return 0; }
        r->totalS = j_num(j_key(rt, re, "duration"), 0);
        legs = j_key(rt, re, "legs");
        for (leg = legs ? j_first(legs, re) : NULL; leg; leg = j_next(leg, re)) {
            const char *le = j_end(leg, re), *steps = j_key(leg, le, "steps"), *st;
            for (st = steps ? j_first(steps, le) : NULL; st; st = j_next(st, le)) {
                const char *se = j_end(st, le), *m = j_key(st, se, "maneuver"), *me, *loc;
                char type[32], mod[32], name[64], ref[32], road[100];
                RTSTEP *s;
                if (!m) continue;
                me = j_end(m, se);
                j_str(j_key(m, me, "type"), me, type, sizeof type);
                j_str(j_key(m, me, "modifier"), me, mod, sizeof mod);
                j_str(j_key(st, se, "name"), se, name, sizeof name);
                j_str(j_key(st, se, "ref"), se, ref, sizeof ref);
                if (name[0] && ref[0]) _snprintf(road, sizeof road, "%s (%s)", name, ref);
                else scopy(road, name[0] ? name : ref, sizeof road);
                road[sizeof road - 1] = 0;
                s = add_step(r);
                if (!s) break;
                loc = j_key(m, me, "location");
                if (loc && *loc == '[') {
                    s->lon = atof(loc + 1);
                    loc = strchr(loc, ',');
                    if (loc) s->lat = atof(loc + 1);
                }
                s->distM = j_num(j_key(st, se, "distance"), 0);
                s->turn = !strcmp(type, "arrive") ? RT_ARRIVE : !strcmp(type, "depart") ? RT_DEPART : osrm_code(type, mod);
                osrm_text(type, mod, road, (int)j_num(j_key(m, me, "exit"), 0), j_num(j_key(m, me, "bearing_after"), 0), s->text, sizeof s->text);
                scopy(s->road, road, sizeof s->road);
            }
        }
    }
    r->kind = RT_ROAD;
    strcpy(r->source, "online");
    route_index(r);
    return r->npts >= 2;
}

/* ======================================================================= */
/* offline road graph (.RDS)                                                */
/* ======================================================================= */
/* file: "TRDS1\0\0\0", int32 nnodes, nedges, npts, nameBytes, bbox (s, w, n, e as 1e-6 deg),
         nodes [nnodes] int32 lat, lon (1e-6 deg)
         edges [nedges] int32 a, b, ptOff, len (decimeters); uint16 npts; uint8 cls; uint8 flags; int32 name
         pts   [npts]   int32 lat, lon         (shape points between a and b)
         names [nameBytes] zero-terminated strings; name = offset, -1 none                      */
typedef struct { int32_t a, b, ptOff, len; uint16_t npts; uint8_t cls, flags; int32_t name; } RDSEDGE;
#define RF_ONEWAY 1

static const int SPEED[RC_COUNT] = { 100, 85, 70, 60, 50, 40, 30, 15, 50 };    /* km/h by class */

typedef struct {
    int nnodes, nedges, npts, nameBytes;
    int32_t *nodes;          /* lat, lon pairs */
    RDSEDGE *edges;
    int32_t *pts;
    char *names;
    int32_t *adjStart, *adj;   /* CSR: adj = edge index * 2 + dir (0 = a->b, 1 = b->a) */
    int capNodes, capEdges, capPts, capNames;
    uint32_t *hash;            /* coordinate -> node + 1 */
    int hashSize;
    int files;
    int32_t s, w, n, e;
} GRAPH;
static GRAPH G;

static unsigned hkey(int32_t la, int32_t lo) { return ((unsigned)la * 2654435761u) ^ ((unsigned)lo * 40503u); }

static int g_grow(void **p, int *cap, int need, int size)
{
    if (need <= *cap) return 1;
    {
        int c = *cap ? *cap : 1024;
        void *n;
        while (c < need) c *= 2;
        n = realloc(*p, (size_t)c * size);
        if (!n) return 0;
        *p = n; *cap = c;
    }
    return 1;
}

static int g_rehash(int size)
{
    int i;
    free(G.hash);
    G.hash = (uint32_t *)calloc(size, sizeof(uint32_t));
    if (!G.hash) { G.hashSize = 0; return 0; }
    G.hashSize = size;
    for (i = 0; i < G.nnodes; i++) {
        unsigned h = hkey(G.nodes[i * 2], G.nodes[i * 2 + 1]) & (size - 1);
        while (G.hash[h]) h = (h + 1) & (size - 1);
        G.hash[h] = i + 1;
    }
    return 1;
}

/* node with these coordinates (shared by two files), or a new one */
static int g_node(int32_t la, int32_t lo)
{
    unsigned h;
    if (G.nnodes * 2 >= G.hashSize && !g_rehash(G.hashSize ? G.hashSize * 2 : 65536)) return -1;
    h = hkey(la, lo) & (G.hashSize - 1);
    while (G.hash[h]) {
        int i = G.hash[h] - 1;
        if (G.nodes[i * 2] == la && G.nodes[i * 2 + 1] == lo) return i;
        h = (h + 1) & (G.hashSize - 1);
    }
    if (!g_grow((void **)&G.nodes, &G.capNodes, (G.nnodes + 1) * 2, sizeof(int32_t))) return -1;
    G.nodes[G.nnodes * 2] = la; G.nodes[G.nnodes * 2 + 1] = lo;
    G.hash[h] = G.nnodes + 1;
    return G.nnodes++;
}

void roads_unload(void)
{
    free(G.nodes); free(G.edges); free(G.pts); free(G.names); free(G.adjStart); free(G.adj); free(G.hash);
    memset(&G, 0, sizeof G);
}

int roads_loaded(void) { return G.nedges > 0; }
int roads_files(void) { return G.files; }
int roads_edges(void) { return G.nedges; }

static int rd32(FILE *f, int32_t *v) { unsigned char b[4]; if (fread(b, 1, 4, f) != 4) return 0; *v = (int32_t)(b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24); return 1; }

/* add one .RDS file to the graph (several files join where they share a point) */
int roads_load_file(const char *path, char *err, int errn)
{
    FILE *f = fopen(path, "rb");
    char magic[8];
    int32_t nn, ne, np, nb, bb[4], i;
    int32_t *map = NULL;
    int baseE = G.nedges, baseP = G.npts, baseN = G.nameBytes, ok = 0;
    if (!f) { _snprintf(err, errn, "cannot open %s", path); err[errn - 1] = 0; return 0; }
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "TRDS1", 5) || !rd32(f, &nn) || !rd32(f, &ne) || !rd32(f, &np) || !rd32(f, &nb) ||
        !rd32(f, &bb[0]) || !rd32(f, &bb[1]) || !rd32(f, &bb[2]) || !rd32(f, &bb[3]) || nn < 0 || ne < 0 || np < 0 || nb < 0) {
        scopy(err, "not a road data file", errn); fclose(f); return 0;
    }
    map = (int32_t *)malloc((nn ? nn : 1) * sizeof(int32_t));
    if (!map) goto mem;
    for (i = 0; i < nn; i++) {
        int32_t la, lo;
        if (!rd32(f, &la) || !rd32(f, &lo)) goto bad;
        if ((map[i] = g_node(la, lo)) < 0) goto mem;
    }
    if (!g_grow((void **)&G.edges, &G.capEdges, G.nedges + ne, sizeof(RDSEDGE))) goto mem;
    for (i = 0; i < ne; i++) {
        RDSEDGE *d = &G.edges[G.nedges + i];
        int32_t v;
        unsigned char b[4];
        if (!rd32(f, &d->a) || !rd32(f, &d->b) || !rd32(f, &d->ptOff) || !rd32(f, &d->len) || fread(b, 1, 4, f) != 4 || !rd32(f, &v)) goto bad;
        d->npts = (uint16_t)(b[0] | b[1] << 8); d->cls = b[2]; d->flags = b[3];
        if (d->a < 0 || d->a >= nn || d->b < 0 || d->b >= nn || d->ptOff < 0 || d->ptOff + d->npts > np || d->cls >= RC_COUNT) goto bad;
        d->a = map[d->a]; d->b = map[d->b]; d->ptOff += baseP;
        d->name = v >= 0 && v < nb ? v + baseN : -1;
    }
    if (!g_grow((void **)&G.pts, &G.capPts, (G.npts + np) * 2, sizeof(int32_t))) goto mem;
    for (i = 0; i < np * 2; i++) if (!rd32(f, &G.pts[G.npts * 2 + i])) goto bad;
    if (!g_grow((void **)&G.names, &G.capNames, G.nameBytes + nb + 1, 1)) goto mem;
    if (nb && fread(G.names + G.nameBytes, 1, nb, f) != (size_t)nb) goto bad;
    G.names[G.nameBytes + nb] = 0;
    G.nedges += ne; G.npts += np; G.nameBytes += nb;
    if (!G.files || bb[0] < G.s) G.s = bb[0];
    if (!G.files || bb[1] < G.w) G.w = bb[1];
    if (!G.files || bb[2] > G.n) G.n = bb[2];
    if (!G.files || bb[3] > G.e) G.e = bb[3];
    G.files++;
    ok = 1;
    goto done;
mem:
    scopy(err, "not enough memory for the road data", errn);
    goto undo;
bad:
    scopy(err, "road data file is damaged", errn);
undo:
    G.nedges = baseE; G.npts = baseP; G.nameBytes = baseN;
done:
    free(map);
    fclose(f);
    return ok;
}

/* build the adjacency lists after loading files */
int roads_finish(void)
{
    int i, *cnt;
    free(G.adjStart); free(G.adj);
    G.adjStart = (int32_t *)calloc(G.nnodes + 1, sizeof(int32_t));
    G.adj = (int32_t *)malloc((G.nedges * 2 + 1) * sizeof(int32_t));
    cnt = (int *)calloc(G.nnodes + 1, sizeof(int));
    if (!G.adjStart || !G.adj || !cnt) { free(cnt); return 0; }
    for (i = 0; i < G.nedges; i++) {
        G.adjStart[G.edges[i].a + 1]++;
        if (!(G.edges[i].flags & RF_ONEWAY)) G.adjStart[G.edges[i].b + 1]++;
    }
    for (i = 0; i < G.nnodes; i++) G.adjStart[i + 1] += G.adjStart[i];
    for (i = 0; i < G.nedges; i++) {
        int a = G.edges[i].a, b = G.edges[i].b;
        G.adj[G.adjStart[a] + cnt[a]++] = i * 2;
        if (!(G.edges[i].flags & RF_ONEWAY)) G.adj[G.adjStart[b] + cnt[b]++] = i * 2 + 1;
    }
    free(cnt);
    free(G.hash); G.hash = NULL; G.hashSize = 0;      /* not needed once loaded */
    return 1;
}

static double nlat(int i) { return G.nodes[i * 2] / 1e6; }
static double nlon(int i) { return G.nodes[i * 2 + 1] / 1e6; }

/* k-th point of edge geometry walking from a (dir 0) or from b (dir 1), k = 0..npts+1 */
static void e_point(const RDSEDGE *d, int dir, int k, double *la, double *lo)
{
    int n = d->npts + 2, j = dir ? n - 1 - k : k;
    if (j == 0) { *la = nlat(d->a); *lo = nlon(d->a); }
    else if (j == n - 1) { *la = nlat(d->b); *lo = nlon(d->b); }
    else { *la = G.pts[(d->ptOff + j - 1) * 2] / 1e6; *lo = G.pts[(d->ptOff + j - 1) * 2 + 1] / 1e6; }
}

/* nearest point on any edge: edge, segment index, fraction along the edge (by length) */
static int snap(double la, double lo, int *seg, double *frac, double *distM)
{
    int i, best = -1;
    double bd = 1e18, kx = cos(la * DEG) * 111320.0, ky = 110540.0;
    for (i = 0; i < G.nedges; i++) {
        const RDSEDGE *d = &G.edges[i];
        int k, n = d->npts + 2;
        double pla, plo, run = 0, len = 0;
        double minla = 1e9, maxla = -1e9, minlo = 1e9, maxlo = -1e9;
        /* quick reject by the end points' box widened by 0.02 deg */
        double ala = nlat(d->a), alo = nlon(d->a), bla = nlat(d->b), blo = nlon(d->b);
        minla = ala < bla ? ala : bla; maxla = ala > bla ? ala : bla;
        minlo = alo < blo ? alo : blo; maxlo = alo > blo ? alo : blo;
        if (d->npts < 40 && (la < minla - 0.02 || la > maxla + 0.02 || lo < minlo - 0.02 || lo > maxlo + 0.02) && best >= 0 && bd < 1000) continue;
        for (k = 1; k < n; k++) {
            double x0, y0, x1, y1, dx, dy, t, px, py, dd;
            e_point(d, 0, k - 1, &pla, &plo);
            x0 = (plo - lo) * kx; y0 = (pla - la) * ky;
            e_point(d, 0, k, &pla, &plo);
            x1 = (plo - lo) * kx; y1 = (pla - la) * ky;
            dx = x1 - x0; dy = y1 - y0;
            t = (dx * dx + dy * dy) > 0 ? -(x0 * dx + y0 * dy) / (dx * dx + dy * dy) : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            px = x0 + t * dx; py = y0 + t * dy;
            dd = px * px + py * py;
            if (dd < bd) { bd = dd; best = i; *seg = k - 1; *frac = run + t * sqrt(dx * dx + dy * dy); }
            run += sqrt(dx * dx + dy * dy);
        }
        len = run;
        if (best == i && len > 0) *frac = *frac / len;
    }
    *distM = sqrt(bd);
    return best;
}

/* binary heap of (f, node) */
typedef struct { float f; int32_t n; } HE;
static void h_push(HE *h, int *n, float f, int32_t node)
{
    int i = (*n)++;
    while (i > 0) { int p = (i - 1) / 2; if (h[p].f <= f) break; h[i] = h[p]; i = p; }
    h[i].f = f; h[i].n = node;
}
static HE h_pop(HE *h, int *n)
{
    HE top = h[0], last = h[--(*n)];
    int i = 0;
    for (;;) {
        int c = i * 2 + 1;
        if (c >= *n) break;
        if (c + 1 < *n && h[c + 1].f < h[c].f) c++;
        if (h[c].f >= last.f) break;
        h[i] = h[c]; i = c;
    }
    if (*n) h[i] = last;
    return top;
}

static double e_cost(const RDSEDGE *d) { return d->len / 10.0 / (SPEED[d->cls] / 3.6); }   /* seconds */

static const char *e_name(const RDSEDGE *d) { return d->name >= 0 ? G.names + d->name : ""; }

/* offline road route from (la1,lo1) to (la2,lo2). 1 = ok */
int roads_route(double la1, double lo1, double la2, double lo2, ROUTE *r, char *err, int errn)
{
    int segS, segD, eS, eD, i, nh = 0, goalVia = -1, *path = NULL, np = 0, capH;
    double fS, fD, dS, dD, best = 1e30, maxv = SPEED[0] / 3.6;
    float *g = NULL;
    int32_t *prev = NULL;
    HE *heap = NULL;
    unsigned char *closed = NULL;
    if (!roads_loaded()) { scopy(err, "no road data loaded (download some first)", errn); return 0; }
    eS = snap(la1, lo1, &segS, &fS, &dS);
    eD = snap(la2, lo2, &segD, &fD, &dD);
    if (eS < 0 || eD < 0) { scopy(err, "no roads near here", errn); return 0; }
    if (dS > 3000 || dD > 3000) { scopy(err, dS > 3000 ? "start is more than 3 km from any road in the road data" : "destination is more than 3 km from any road in the road data", errn); return 0; }
    g = (float *)malloc(G.nnodes * sizeof(float));
    prev = (int32_t *)malloc(G.nnodes * sizeof(int32_t));
    closed = (unsigned char *)calloc(G.nnodes, 1);
    capH = G.nedges * 2 + 16;
    heap = (HE *)malloc(capH * sizeof(HE));
    if (!g || !prev || !closed || !heap) { scopy(err, "not enough memory to route", errn); goto out; }
    for (i = 0; i < G.nnodes; i++) { g[i] = 1e30f; prev[i] = -1; }
    {
        const RDSEDGE *s = &G.edges[eS];
        double c = e_cost(s);
        /* leave the start edge toward b (forward) or toward a (if two-way) */
        g[s->b] = (float)(c * (1 - fS)); prev[s->b] = -2;
        h_push(heap, &nh, g[s->b] + (float)(hav_m(nlat(s->b), nlon(s->b), la2, lo2) / maxv), s->b);
        if (!(s->flags & RF_ONEWAY) || fS * s->len / 10.0 < 2.0) {   /* two-way, or standing on node a */
            if ((float)(c * fS) < g[s->a]) { g[s->a] = (float)(c * fS); prev[s->a] = -3; }
            h_push(heap, &nh, g[s->a] + (float)(hav_m(nlat(s->a), nlon(s->a), la2, lo2) / maxv), s->a);
        }
    }
    if (eS == eD && (fD >= fS || !(G.edges[eS].flags & RF_ONEWAY))) {      /* same road piece */
        best = e_cost(&G.edges[eS]) * fabs(fD - fS);
        goalVia = -4;
    }
    while (nh > 0) {
        HE t = h_pop(heap, &nh);
        int u = t.n, k;
        if (closed[u]) continue;
        if (t.f >= best) break;
        closed[u] = 1;
        {   /* reaching the destination edge from its end points */
            const RDSEDGE *d = &G.edges[eD];
            double c = e_cost(d);
            if (u == d->a && g[u] + c * fD < best) { best = g[u] + c * fD; goalVia = d->a; }
            if (u == d->b && (!(d->flags & RF_ONEWAY) || (1 - fD) * d->len / 10.0 < 2.0) && g[u] + c * (1 - fD) < best) {
                best = g[u] + c * (1 - fD); goalVia = d->b;           /* two-way, or the goal is on node b */
            }
        }
        for (k = G.adjStart[u]; k < G.adjStart[u + 1]; k++) {
            int ed = G.adj[k] >> 1, dir = G.adj[k] & 1;
            const RDSEDGE *d = &G.edges[ed];
            int v = dir ? d->a : d->b;
            float nd = g[u] + (float)e_cost(d);
            if (nd < g[v] && !closed[v]) {
                g[v] = nd; prev[v] = G.adj[k];
                if (nh < capH) h_push(heap, &nh, nd + (float)(hav_m(nlat(v), nlon(v), la2, lo2) / maxv), v);
            }
        }
    }
    if (goalVia == -1) { scopy(err, "no road connection between these points in the road data", errn); goto out; }

    /* walk back: list of (edge*2+dir) from start to the goal node */
    path = (int *)malloc((G.nnodes > 0 ? G.nnodes : 1) * sizeof(int));
    if (!path) { scopy(err, "not enough memory to route", errn); goto out; }
    if (goalVia >= 0) {
        int v = goalVia;
        while (prev[v] >= 0 && np < G.nnodes) {
            int ed = prev[v] >> 1, dir = prev[v] & 1;
            path[np++] = prev[v];
            v = dir ? G.edges[ed].b : G.edges[ed].a;
        }
        for (i = 0; i < np / 2; i++) { int t = path[i]; path[i] = path[np - 1 - i]; path[np - 1 - i] = t; }
    }

    /* geometry: start -> along start edge -> path edges -> along dest edge -> destination */
    memset(r, 0, sizeof *r);
    add_pt(r, la1, lo1);
    {
        const RDSEDGE *s = &G.edges[eS];
        int n = s->npts + 2, k;
        double la, lo;
        if (goalVia == -4) {
            int fwd = fD >= fS, a = segS + (fwd ? 1 : 0), b = segD + (fwd ? 0 : 1);
            if (fwd) for (k = a; k <= b && k < n; k++) { e_point(s, 0, k, &la, &lo); add_pt(r, la, lo); }
            else for (k = a; k >= b && k >= 0; k--) { e_point(s, 0, k, &la, &lo); add_pt(r, la, lo); }
        } else {
            int startNode = np ? ((path[0] & 1) ? G.edges[path[0] >> 1].b : G.edges[path[0] >> 1].a) : goalVia;
            if (startNode == s->b) for (k = segS + 1; k < n; k++) { e_point(s, 0, k, &la, &lo); add_pt(r, la, lo); }
            else for (k = segS; k >= 0; k--) { e_point(s, 0, k, &la, &lo); add_pt(r, la, lo); }
            for (i = 0; i < np; i++) {
                const RDSEDGE *d = &G.edges[path[i] >> 1];
                int dir = path[i] & 1;
                for (k = 1; k < d->npts + 2; k++) { e_point(d, dir, k, &la, &lo); add_pt(r, la, lo); }
            }
            {
                const RDSEDGE *d = &G.edges[eD];
                if (goalVia == d->a) for (k = 1; k <= segD; k++) { e_point(d, 0, k, &la, &lo); add_pt(r, la, lo); }
                else for (k = d->npts; k > segD; k--) { e_point(d, 0, k, &la, &lo); add_pt(r, la, lo); }
            }
        }
    }
    add_pt(r, la2, lo2);

    /* instructions: a step where the road name changes or the road turns at a junction.
       The last piece (onto the destination's road) counts as a junction too. */
    if (goalVia >= 0 && np < G.nnodes) {
        const RDSEDGE *d = &G.edges[eD];
        int last = np ? path[np - 1] : -1;
        if (last < 0 || (last >> 1) != eD) path[np++] = eD * 2 + (goalVia == d->a ? 0 : 1);
    }
    {
        RTSTEP *st = add_step(r);
        const char *cur = e_name(&G.edges[eS]);
        double b0 = r->npts > 1 ? bearing(r->pts[0], r->pts[1], r->pts[2], r->pts[3]) : 0;
        if (st) {
            st->lat = la1; st->lon = lo1; st->turn = RT_DEPART;
            _snprintf(st->text, sizeof st->text, "Head %s%s%.60s", COMPASS[((int)((b0 + 22.5) / 45)) & 7], cur[0] ? " on " : "", cur);
            st->text[sizeof st->text - 1] = 0;
            scopy(st->road, cur, sizeof st->road);
        }
        for (i = 0; i < np; i++) {
            const RDSEDGE *d = &G.edges[path[i] >> 1], *p2 = i ? &G.edges[path[i - 1] >> 1] : &G.edges[eS];
            int dir = path[i] & 1, pdir = i ? (path[i - 1] & 1) : 0, node = dir ? d->b : d->a, deg;
            double ia, io, oa, oo, jl = nlat(node), jo = nlon(node), bin, bout, ang;
            const char *nm = e_name(d);
            deg = G.adjStart[node + 1] - G.adjStart[node];
            if (i == 0) {      /* the start edge's direction depends on which end we left by */
                pdir = (node == G.edges[eS].a) ? 1 : 0;
            }
            e_point(p2, pdir, p2->npts, &ia, &io);               /* point before the junction */
            e_point(d, dir, 1, &oa, &oo);                        /* point after it */
            bin = bearing(ia, io, jl, jo);
            bout = bearing(jl, jo, oa, oo);
            ang = bout - bin;
            while (ang > 180) ang -= 360;
            while (ang < -180) ang += 360;
            if ((strcmp(nm, cur) && (nm[0] || fabs(ang) > 40)) || (fabs(ang) > 50 && deg > 2)) {
                RTSTEP *s2 = add_step(r);
                if (!s2) break;
                s2->lat = jl; s2->lon = jo;
                s2->turn = turn_code(ang);
                turn_text(s2->turn, nm, s2->text, sizeof s2->text);
                scopy(s2->road, nm, sizeof s2->road);
                cur = nm;
            }
        }
        st = add_step(r);
        if (st) { st->lat = la2; st->lon = lo2; st->turn = RT_ARRIVE; strcpy(st->text, "Arrive at the destination"); }
    }
    r->kind = RT_ROAD;
    strcpy(r->source, "offline");
    route_index(r);
    {
        /* time estimate from the path's road classes */
        double secs = best;
        r->totalS = secs;
        for (i = 0; i < r->nsteps - 1; i++) r->steps[i].distM = r->steps[i + 1].at - r->steps[i].at;
    }
out:
    free(g); free(prev); free(closed); free(heap); free(path);
    return r->npts >= 2 && goalVia != -1;
}

/* ======================================================================= */
/* building .RDS from an Overpass answer                                    */
/* ======================================================================= */
static int road_class(const char *hw)
{
    static const char *const C[] = { "motorway", "trunk", "primary", "secondary", "tertiary", "unclassified",
                                     "residential", "service", NULL };
    int i;
    size_t l = strlen(hw);
    if (l > 5 && !strcmp(hw + l - 5, "_link")) return RC_LINK;
    if (!strcmp(hw, "living_street") || !strcmp(hw, "road")) return RC_RESIDENTIAL;
    for (i = 0; C[i]; i++) if (!strcmp(hw, C[i])) return i;
    return -1;
}

void overpass_query(char *out, int n, int mainOnly, double s, double w, double nn, double e, const char *region)
{
    const char *re = mainOnly ? "^(motorway|trunk|primary|secondary)(_link)?$"
                              : "^(motorway|trunk|primary|secondary|tertiary|unclassified|residential|living_street|service|road)(_link)?$";
    if (region && region[0])
        _snprintf(out, n, "[out:json][timeout:600];area[\"name\"=\"%s\"][\"boundary\"=\"administrative\"]->.a;"
                          "way(area.a)[\"highway\"~\"%s\"];out body;>;out skel qt;", region, re);
    else
        _snprintf(out, n, "[out:json][timeout:180];way[\"highway\"~\"%s\"](%.5f,%.5f,%.5f,%.5f);out body;>;out skel qt;",
                  re, s, w, nn, e);
    out[n - 1] = 0;
}

/* form-encode a query for an HTTP POST body ("data=...") */
int url_form(const char *in, char *out, int n)
{
    static const char H[] = "0123456789ABCDEF";
    int k = 0;
    k += _snprintf(out, n, "data=");
    for (; *in && k < n - 4; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[k++] = (char)c;
        else if (c == ' ') out[k++] = '+';
        else { out[k++] = '%'; out[k++] = H[c >> 4]; out[k++] = H[c & 15]; }
    }
    out[k] = 0;
    return *in ? -1 : k;
}

/* id -> index table for OSM node ids */
typedef struct { unsigned long long *key; int32_t *val; int size, n; } IDMAP;
static int id_put(IDMAP *m, unsigned long long id, int32_t v)
{
    unsigned h;
    if (m->n * 2 >= m->size) {
        IDMAP o = *m;
        int i, ns = m->size ? m->size * 2 : 65536;
        m->key = (unsigned long long *)calloc(ns, sizeof(unsigned long long));
        m->val = (int32_t *)malloc(ns * sizeof(int32_t));
        if (!m->key || !m->val) { free(m->key); free(m->val); *m = o; return 0; }
        m->size = ns; m->n = 0;
        for (i = 0; i < o.size; i++) if (o.key[i]) id_put(m, o.key[i], o.val[i]);
        free(o.key); free(o.val);
    }
    h = (unsigned)((id * 0x9E3779B97F4A7C15ULL) >> 32) & (m->size - 1);
    while (m->key[h] && m->key[h] != id) h = (h + 1) & (m->size - 1);
    if (!m->key[h]) { m->key[h] = id; m->n++; }
    m->val[h] = v;
    return 1;
}
static int32_t id_get(const IDMAP *m, unsigned long long id)
{
    unsigned h;
    if (!m->size) return -1;
    h = (unsigned)((id * 0x9E3779B97F4A7C15ULL) >> 32) & (m->size - 1);
    while (m->key[h]) { if (m->key[h] == id) return m->val[h]; h = (h + 1) & (m->size - 1); }
    return -1;
}

static void wr32(FILE *f, int32_t v) { unsigned char b[4]; b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24); fwrite(b, 1, 4, f); }

/* Douglas-Peucker on shape points (meters), keeps ends */
static void dp_keep(const int32_t *p, int a, int b, double tol, unsigned char *keep)
{
    int i, idx = -1;
    double md = 0, kx = cos(p[a * 2] / 1e6 * DEG) * 0.11132, ky = 0.11054;    /* m per 1e-6 deg */
    double ax = p[a * 2 + 1] * kx, ay = p[a * 2] * ky, bx = p[b * 2 + 1] * kx, by = p[b * 2] * ky, dx = bx - ax, dy = by - ay;
    double L = dx * dx + dy * dy;
    if (b <= a + 1) return;
    for (i = a + 1; i < b; i++) {
        double x = p[i * 2 + 1] * kx, y = p[i * 2] * ky, t = L > 0 ? ((x - ax) * dx + (y - ay) * dy) / L : 0, ex, ey, d;
        if (t < 0) t = 0;
            if (t > 1) t = 1;
        ex = ax + t * dx - x; ey = ay + t * dy - y;
        d = ex * ex + ey * ey;
        if (d > md) { md = d; idx = i; }
    }
    if (idx >= 0 && md > tol * tol) { keep[idx] = 1; dp_keep(p, a, idx, tol, keep); dp_keep(p, idx, b, tol, keep); }
}

/* Overpass JSON (ways with node lists + nodes) -> .RDS file. Returns edges written, -1 on error */
int overpass_to_rds(const char *json, const char *outPath, char *err, int errn)
{
    const char *e = json + strlen(json), *els = j_key(json, e, "elements"), *el;
    IDMAP nodes = { 0 };
    int32_t *coord = NULL, *uses = NULL, *wayNodes = NULL;
    int ncoord = 0, capCoord = 0, nwn = 0, capWn = 0, i, edges = 0, wrote = -1;
    /* ways as (first index into wayNodes, count, class, flags, name offset) */
    typedef struct { int32_t first, count; int cls, flags, name; } WAY;
    WAY *ways = NULL;
    int nways = 0, capWays = 0;
    char *names = NULL;
    int nameBytes = 0, capNames = 0;
    int32_t bb[4] = { 0x7fffffff, 0x7fffffff, -0x7fffffff, -0x7fffffff };
    FILE *f = NULL;
    if (!els) {
        char rem[160];
        j_str(j_key(json, e, "remark"), e, rem, sizeof rem);
        _snprintf(err, errn, "map data server: %s", rem[0] ? rem : "unexpected answer");
        err[errn - 1] = 0;
        return -1;
    }
    /* pass 1: nodes */
    for (el = j_first(els, e); el; el = j_next(el, e)) {
        const char *ee = j_end(el, e), *t = j_key(el, ee, "type");
        if (t && !strncmp(t, "\"node\"", 6)) {
            unsigned long long id = (unsigned long long)pdouble(j_key(el, ee, "id"), NULL);
            double la = j_num(j_key(el, ee, "lat"), 0), lo = j_num(j_key(el, ee, "lon"), 0);
            if (!g_grow((void **)&coord, &capCoord, (ncoord + 1) * 2, sizeof(int32_t)) || !id_put(&nodes, id, ncoord)) goto mem;
            coord[ncoord * 2] = (int32_t)floor(la * 1e6 + 0.5); coord[ncoord * 2 + 1] = (int32_t)floor(lo * 1e6 + 0.5);
            ncoord++;
        }
    }
    uses = (int32_t *)calloc(ncoord + 1, sizeof(int32_t));
    if (!uses) goto mem;
    /* pass 2: ways */
    for (el = j_first(els, e); el; el = j_next(el, e)) {
        const char *ee = j_end(el, e), *t = j_key(el, ee, "type"), *nl, *tags, *te, *nd;
        char hw[40], one[16], name[80], ref[40], both[120];
        int cls, start = nwn;
        WAY *w;
        if (!t || strncmp(t, "\"way\"", 5)) continue;
        tags = j_key(el, ee, "tags");
        if (!tags) continue;
        te = j_end(tags, ee);
        j_str(j_key(tags, te, "highway"), te, hw, sizeof hw);
        cls = road_class(hw);
        if (cls < 0) continue;
        j_str(j_key(tags, te, "oneway"), te, one, sizeof one);
        j_str(j_key(tags, te, "name"), te, name, sizeof name);
        j_str(j_key(tags, te, "ref"), te, ref, sizeof ref);
        nl = j_key(el, ee, "nodes");
        for (nd = nl ? j_first(nl, ee) : NULL; nd; nd = j_next(nd, ee)) {
            int32_t idx = id_get(&nodes, (unsigned long long)pdouble(nd, NULL));
            if (idx < 0) continue;
            if (!g_grow((void **)&wayNodes, &capWn, nwn + 1, sizeof(int32_t))) goto mem;
            wayNodes[nwn++] = idx;
        }
        if (nwn - start < 2) { nwn = start; continue; }
        if (!strcmp(one, "-1")) {                   /* one-way against the drawing direction: flip */
            int a = start, b = nwn - 1;
            while (a < b) { int32_t x = wayNodes[a]; wayNodes[a] = wayNodes[b]; wayNodes[b] = x; a++; b--; }
        }
        if (!g_grow((void **)&ways, &capWays, nways + 1, sizeof(WAY))) goto mem;
        w = &ways[nways++];
        w->first = start; w->count = nwn - start; w->cls = cls;
        w->flags = (!strcmp(one, "yes") || !strcmp(one, "1") || !strcmp(one, "-1") || cls == RC_MOTORWAY) ? RF_ONEWAY : 0;
        if (!strcmp(one, "no")) w->flags = 0;
        if (name[0] && ref[0]) _snprintf(both, sizeof both, "%s (%s)", name, ref);
        else scopy(both, name[0] ? name : ref, sizeof both);
        both[sizeof both - 1] = 0;
        w->name = -1;
        if (both[0]) {
            int l = (int)strlen(both) + 1;
            if (!g_grow((void **)&names, &capNames, nameBytes + l, 1)) goto mem;
            memcpy(names + nameBytes, both, l);
            w->name = nameBytes;
            nameBytes += l;
        }
        for (i = start; i < nwn; i++) uses[wayNodes[i]] += (i == start || i == nwn - 1) ? 2 : 1;
    }
    if (!nways) { scopy(err, "no roads in this area", errn); goto out; }

    /* graph: nodes = junctions and way ends; edges = pieces of ways between them */
    {
        int32_t *gid = (int32_t *)malloc((ncoord + 1) * sizeof(int32_t)), ngn = 0, npts = 0, w;
        unsigned char *keep = NULL;
        int capKeep = 0;
        if (!gid) goto mem;
        for (i = 0; i < ncoord; i++) gid[i] = uses[i] >= 2 ? ngn++ : -1;
        f = fopen(outPath, "wb");
        if (!f) { free(gid); _snprintf(err, errn, "cannot write %s", outPath); err[errn - 1] = 0; goto out; }
        fwrite("TRDS1\0\0\0", 1, 8, f);
        for (i = 0; i < 8; i++) wr32(f, 0);          /* counts + bbox, filled in at the end */
        for (i = 0; i < ncoord; i++) if (gid[i] >= 0) {
            wr32(f, coord[i * 2]); wr32(f, coord[i * 2 + 1]);
            if (coord[i * 2] < bb[0]) bb[0] = coord[i * 2];
            if (coord[i * 2 + 1] < bb[1]) bb[1] = coord[i * 2 + 1];
            if (coord[i * 2] > bb[2]) bb[2] = coord[i * 2];
            if (coord[i * 2 + 1] > bb[3]) bb[3] = coord[i * 2 + 1];
        }
        /* edges, then points: write edges to a temp list first */
        {
            typedef struct { int32_t a, b, off, len; int npts, cls, flags, name; } TE;
            TE *te = NULL;
            int nte = 0, capTe = 0;
            int32_t *pp = NULL;
            int npp = 0, capPp = 0;
            for (w = 0; w < nways; w++) {
                WAY *wy = &ways[w];
                int s = wy->first, end = wy->first + wy->count - 1, k;
                while (s < end) {
                    int t2 = s + 1;
                    double len = 0;
                    while (t2 < end && gid[wayNodes[t2]] < 0) t2++;
                    for (k = s; k < t2; k++) {
                        int32_t *p0 = &coord[wayNodes[k] * 2], *p1 = &coord[wayNodes[k + 1] * 2];
                        len += hav_m(p0[0] / 1e6, p0[1] / 1e6, p1[0] / 1e6, p1[1] / 1e6);
                    }
                    if (wayNodes[s] != wayNodes[t2] || len > 0) {
                        int32_t *tmp;
                        int m = t2 - s + 1, kk, kept = 0;
                        tmp = (int32_t *)malloc(m * 2 * sizeof(int32_t));
                        if (!tmp || !g_grow((void **)&keep, &capKeep, m, 1)) { free(tmp); free(gid); goto mem; }
                        for (k = 0; k < m; k++) { tmp[k * 2] = coord[wayNodes[s + k] * 2]; tmp[k * 2 + 1] = coord[wayNodes[s + k] * 2 + 1]; }
                        memset(keep, 0, m);
                        dp_keep(tmp, 0, m - 1, 4.0, keep);
                        if (!g_grow((void **)&te, &capTe, nte + 1, sizeof(TE))) { free(tmp); free(gid); goto mem; }
                        te[nte].a = gid[wayNodes[s]]; te[nte].b = gid[wayNodes[t2]];
                        te[nte].off = npp; te[nte].len = (int32_t)(len * 10 + 0.5);
                        te[nte].cls = wy->cls; te[nte].flags = wy->flags; te[nte].name = wy->name;
                        for (kk = 1; kk < m - 1; kk++) if (keep[kk] && kept < 65000) {
                            if (!g_grow((void **)&pp, &capPp, (npp + 1) * 2, sizeof(int32_t))) { free(tmp); free(gid); goto mem; }
                            pp[npp * 2] = tmp[kk * 2]; pp[npp * 2 + 1] = tmp[kk * 2 + 1]; npp++; kept++;
                        }
                        te[nte].npts = kept;
                        nte++;
                        free(tmp);
                    }
                    s = t2;
                }
            }
            for (i = 0; i < nte; i++) {
                unsigned char b[4];
                wr32(f, te[i].a); wr32(f, te[i].b); wr32(f, te[i].off); wr32(f, te[i].len);
                b[0] = (unsigned char)te[i].npts; b[1] = (unsigned char)(te[i].npts >> 8); b[2] = (unsigned char)te[i].cls; b[3] = (unsigned char)te[i].flags;
                fwrite(b, 1, 4, f);
                wr32(f, te[i].name);
            }
            for (i = 0; i < npp * 2; i++) wr32(f, pp[i]);
            if (nameBytes) fwrite(names, 1, nameBytes, f);
            edges = nte; npts = npp;
            free(te); free(pp);
        }
        fseek(f, 8, SEEK_SET);
        wr32(f, ngn); wr32(f, edges); wr32(f, npts); wr32(f, nameBytes);
        wr32(f, bb[0]); wr32(f, bb[1]); wr32(f, bb[2]); wr32(f, bb[3]);
        if (ferror(f)) { scopy(err, "could not write the road data file", errn); fclose(f); f = NULL; remove(outPath); free(gid); goto out; }
        fclose(f); f = NULL;
        free(gid); free(keep);
        wrote = edges;
    }
    goto out;
mem:
    scopy(err, "not enough memory for this much road data (try a smaller area)", errn);
    if (f) { fclose(f); f = NULL; remove(outPath); }
out:
    free(nodes.key); free(nodes.val); free(coord); free(uses); free(wayNodes); free(ways); free(names);
    return wrote;
}

/* ======================================================================= */
/* waypoint routes (TAK routes, off-road legs)                              */
/* ======================================================================= */
int route_from_points(ROUTE *r, const double *pts, int n, const char *const *names, const char *routeName)
{
    int i;
    memset(r, 0, sizeof *r);
    r->kind = RT_LEGS;
    strcpy(r->source, "legs");
    scopy(r->name, routeName ? routeName : "Route", sizeof r->name);
    r->wp = (RTPT *)calloc(n > 0 ? n : 1, sizeof(RTPT));
    if (!r->wp) return 0;
    for (i = 0; i < n; i++) {
        RTSTEP *s;
        r->wp[i].lat = pts[i * 2]; r->wp[i].lon = pts[i * 2 + 1];
        if (names && names[i] && names[i][0]) scopy(r->wp[i].name, names[i], sizeof r->wp[i].name);
        else if (i == 0) strcpy(r->wp[i].name, "Start");
        else if (i == n - 1) strcpy(r->wp[i].name, "End");
        else sprintf(r->wp[i].name, "CP%d", i);
        if (!add_pt(r, pts[i * 2], pts[i * 2 + 1])) return 0;
        s = add_step(r);
        if (!s) return 0;
        s->lat = pts[i * 2]; s->lon = pts[i * 2 + 1];
        s->turn = i == 0 ? RT_DEPART : i == n - 1 ? RT_ARRIVE : RT_WAYPOINT;
        if (i == 0) _snprintf(s->text, sizeof s->text, "Start at %s", r->wp[i].name);
        else if (i == n - 1) _snprintf(s->text, sizeof s->text, "Arrive at %s", r->wp[i].name);
        else _snprintf(s->text, sizeof s->text, "Go to %s", r->wp[i].name);
        s->text[sizeof s->text - 1] = 0;
    }
    r->nwp = n;
    route_index(r);
    for (i = 0; i < r->nsteps - 1; i++) r->steps[i].distM = r->steps[i + 1].at - r->steps[i].at;
    return n >= 2;
}

/* ATAK route (b-m-r) out: waypoints as linked b-m-p-w points */
int route_cot(const ROUTE *r, const char *uid, const char *myUid, const char *myCs, const char *timeNow, const char *timeStale,
              int driving, char *out, int max)
{
    int n, k;
    char nm[100], cs[100];
    xesc(r->name, nm, sizeof nm);
    xesc(myCs, cs, sizeof cs);
    n = _snprintf(out, max,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<event version=\"2.0\" uid=\"%s\" type=\"b-m-r\" time=\"%s\" start=\"%s\" stale=\"%s\" how=\"h-e\">"
        "<point lat=\"%.7f\" lon=\"%.7f\" hae=\"0.0\" ce=\"9999999.0\" le=\"9999999.0\"/><detail>",
        uid, timeNow, timeNow, timeStale, r->npts ? r->pts[0] : 0, r->npts ? r->pts[1] : 0);
    for (k = 0; k < r->nwp && n < max - 300; k++) {
        char wn[80];
        xesc(r->wp[k].name, wn, sizeof wn);
        n += _snprintf(out + n, max - n,
            "<link uid=\"%s.wp%d\" callsign=\"%s\" type=\"%s\" point=\"%.7f,%.7f,0\" remarks=\"\" relation=\"c\"/>",
            uid, k, wn, (k == 0 || k == r->nwp - 1) ? "b-m-p-w" : "b-m-p-c", r->wp[k].lat, r->wp[k].lon);
    }
    if (n < max - 600)
        n += _snprintf(out + n, max - n,
            "<link_attr planningmethod=\"Infil\" color=\"-1\" method=\"%s\" prefix=\"CP\" type=\"%s\" stroke=\"3\" "
            "direction=\"Infil\" routetype=\"Primary\" order=\"Ascending Check Points\"/>"
            "<strokeColor value=\"-1\"/><strokeWeight value=\"3.0\"/><__routeinfo><__navcues/></__routeinfo>"
            "<contact callsign=\"%s\"/><remarks/><archive/><labels_on value=\"false\"/>"
            "<creator uid=\"%s\" callsign=\"%s\" time=\"%s\" type=\"a-f-G-U-C\"/>"
            "<link uid=\"%s\" type=\"a-f-G-U-C\" parent_callsign=\"%s\" relation=\"p-p\"/></detail></event>",
            driving ? "Driving" : "Walking", driving ? "Vehicle" : "On Foot", nm, myUid, cs, timeNow, myUid, cs);
    return n < max ? n : -1;
}

/* ======================================================================= */
/* following                                                                */
/* ======================================================================= */
/* Where are we on the route? Moves r->progress forward (never back by more than 50 m),
   fills the next step and the distance to it, and how far we are from the line. */
void route_follow(ROUTE *r, double la, double lo, int *nextStep, double *toStepM, double *offRouteM, double *leftM)
{
    int i, best = -1, from, to;
    double bd = 1e18, at = r->progress, kx = cos(la * DEG) * 111320.0, ky = 110540.0;
    *nextStep = -1; *toStepM = 0; *offRouteM = 0; *leftM = 0;
    if (!r->cum || r->npts < 2) return;
    /* search a window ahead of where we were (whole route the first time) */
    from = 0; to = r->npts - 1;
    if (r->progressSeg > 0) {
        from = r->progressSeg > 20 ? r->progressSeg - 20 : 0;
        while (to > from && r->cum[to] - r->cum[r->progressSeg] > 5000) to--;
        if (to < r->npts - 1) to++;
    }
    for (i = from; i < to; i++) {
        double x0 = (r->pts[i * 2 + 1] - lo) * kx, y0 = (r->pts[i * 2] - la) * ky;
        double x1 = (r->pts[(i + 1) * 2 + 1] - lo) * kx, y1 = (r->pts[(i + 1) * 2] - la) * ky;
        double dx = x1 - x0, dy = y1 - y0, L = dx * dx + dy * dy, t = L > 0 ? -(x0 * dx + y0 * dy) / L : 0, px, py, d, pos;
        if (t < 0) t = 0;
            if (t > 1) t = 1;
        px = x0 + t * dx; py = y0 + t * dy;
        d = px * px + py * py;
        pos = r->cum[i] + t * sqrt(L);
        if (pos < r->progress - 50) d += 1e6;        /* don't jump back along the route */
        if (d < bd) { bd = d; best = i; at = pos; }
    }
    if (best < 0) return;
    *offRouteM = sqrt(bd);
    if (*offRouteM < 120) { r->progress = at; r->progressSeg = best; }
    *leftM = r->totalM - r->progress;
    for (i = 0; i < r->nsteps; i++) if (r->steps[i].at > r->progress + 15) { *nextStep = i; *toStepM = r->steps[i].at - r->progress; return; }
    *nextStep = r->nsteps - 1;
    *toStepM = *leftM;
}

void route_reset_progress(ROUTE *r) { r->progress = 0; r->progressSeg = 0; }

/* the point "at" meters along the route */
void route_point_at(const ROUTE *r, double at, double *la, double *lo)
{
    int i;
    if (!r->cum || r->npts < 2) { *la = r->npts ? r->pts[0] : 0; *lo = r->npts ? r->pts[1] : 0; return; }
    if (at <= 0) { *la = r->pts[0]; *lo = r->pts[1]; return; }
    for (i = r->progressSeg > 0 ? r->progressSeg : 1; i < r->npts; i++) if (r->cum[i] >= at) break;
    if (i >= r->npts) { *la = r->pts[(r->npts - 1) * 2]; *lo = r->pts[(r->npts - 1) * 2 + 1]; return; }
    if (i < 1) i = 1;
    {
        double seg = r->cum[i] - r->cum[i - 1], t = seg > 0 ? (at - r->cum[i - 1]) / seg : 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        *la = r->pts[(i - 1) * 2] + t * (r->pts[i * 2] - r->pts[(i - 1) * 2]);
        *lo = r->pts[(i - 1) * 2 + 1] + t * (r->pts[i * 2 + 1] - r->pts[(i - 1) * 2 + 1]);
    }
}

/* ------------------------------------------------------------------ */
/* map tiles along a route (for offline use)                            */
/* ------------------------------------------------------------------ */
#define RT_HASH 65536L                         /* per zoom; open addressing, keys x*2^16+y+1 (zoom 16 at most) */
long route_tiles(const double *pts, int n, double bufKm, int z0, int z1, long max,
                 void (*add)(int z, int x, int y, void *ctx), void *ctx)
{
    unsigned long *set;
    long total = 0;
    int z, i;
    if (z1 > 16) z1 = 16;
    if (!pts || n < 1 || z0 > z1) return 0;
    set = (unsigned long *)malloc(RT_HASH * sizeof *set);
    if (!set) return -1;
    for (z = z0; z <= z1; z++) {
        long inZ = 0, maxT = (1L << z) - 1;
        memset(set, 0, RT_HASH * sizeof *set);
        for (i = 0; i < n; i++) {
            double ax, ay, bx, by, len, step, t, mpp, bufPx;
            int k, ns;
            merc_world(pts[i * 2], pts[i * 2 + 1], z, &ax, &ay);
            if (i + 1 < n) merc_world(pts[i * 2 + 2], pts[i * 2 + 3], z, &bx, &by); else { bx = ax; by = ay; }
            mpp = 156543.034 * cos(pts[i * 2] * 3.14159265358979 / 180.0) / (double)(1L << z);
            bufPx = bufKm * 1000.0 / (mpp > 0.01 ? mpp : 0.01);
            len = sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
            step = bufPx < 128 ? (bufPx > 8 ? bufPx : 8) : 128;
            ns = (int)(len / step) + 1;
            for (k = 0; k <= ns; k++) {
                long tx0, tx1, ty0, ty1, tx, ty;
                double px, py;
                t = ns ? (double)k / ns : 0;
                px = ax + (bx - ax) * t; py = ay + (by - ay) * t;
                tx0 = (long)((px - bufPx) / 256); tx1 = (long)((px + bufPx) / 256);
                ty0 = (long)((py - bufPx) / 256); ty1 = (long)((py + bufPx) / 256);
                if (tx0 < 0) tx0 = 0;
                if (ty0 < 0) ty0 = 0;
                if (tx1 > maxT) tx1 = maxT;
                if (ty1 > maxT) ty1 = maxT;
                for (tx = tx0; tx <= tx1; tx++)
                    for (ty = ty0; ty <= ty1; ty++) {
                        unsigned long key = (((unsigned long)tx << 16) | (unsigned long)ty) + 1UL, hsh = (key * 2654435761UL) % RT_HASH;
                        while (set[hsh] && set[hsh] != key) hsh = (hsh + 1) % RT_HASH;
                        if (set[hsh]) continue;
                        if (inZ >= RT_HASH * 3 / 4 || total >= max) { free(set); return -1; }
                        set[hsh] = key;
                        inZ++; total++;
                        if (add) add(z, (int)tx, (int)ty, ctx);
                    }
            }
        }
    }
    free(set);
    return total;
}
