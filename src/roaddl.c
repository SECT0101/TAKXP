/* TAK98 / DOS TAK - routing network side (portable): online directions (OSRM) and road data downloads
   from OpenStreetMap (Overpass API) into ROADS\*.RDS, plus loading that folder. */
#include "portable.h"
#include "route.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

/* one HTTPS (or HTTP) request to a public server, answer as a 0-terminated string */
static int fetch(const char *url, const char *method, const char *body, const char *ctype, int waitMs, char **resp, char *err, int errn)
{
    char host[128], path[1600];
    int tls, port, st, rl = 0, ka;
    CONNOPT o;
    CONN *c;
    unsigned char *r = NULL;
    *resp = NULL;
    if (!url_split(url, &tls, host, sizeof host, &port, path, sizeof path)) { scopy(err, "bad server address", errn); return -1; }
    memset(&o, 0, sizeof o);
    o.tls = tls;
    o.verifyName = 1;                  /* public servers: check the name, built-in root certificates */
    o.connectTimeoutMs = 20000;
    o.readTimeoutMs = waitMs;          /* map data servers can think for minutes before they answer */
    c = conn_open(host, port, &o, err, errn);
    if (!c) return -1;
    st = http_request_ex(c, method, host, path, ctype, "Accept: application/json\r\n",
                         (const unsigned char *)body, body ? (int)strlen(body) : 0, &r, &rl, &ka);
    conn_close(c);
    if (st < 0) {
        _snprintf(err, errn, "no answer from %s within %d seconds (the server may be busy - try again later, or a smaller area)", host, waitMs / 1000);
        err[errn - 1] = 0;
        free(r);
        return -1;
    }
    *resp = (char *)malloc(rl + 1);
    if (!*resp) { free(r); scopy(err, "out of memory", errn); return -1; }
    memcpy(*resp, r, rl);
    (*resp)[rl] = 0;
    free(r);
    return st;
}

/* online road route. base = "https://router.project-osrm.org" */
int osrm_fetch(const char *base, double la1, double lo1, double la2, double lo2, ROUTE *r, char *err, int errn)
{
    char url[400], path[300], *resp;
    int st, ok;
    osrm_path(path, sizeof path, la1, lo1, la2, lo2);
    _snprintf(url, sizeof url, "%s%s", base, path);
    url[sizeof url - 1] = 0;
    {   /* "https://host/" + path: drop a doubled slash */
        char *p = strstr(url + 8, "//");
        if (p) memmove(p, p + 1, strlen(p));
    }
    st = fetch(url, "GET", NULL, NULL, 60000, &resp, err, errn);
    if (st < 0) return 0;
    if (st != 200 && st != 400) {
        _snprintf(err, errn, "routing server answered HTTP %d%s", st, st == 429 ? " (busy - try again in a minute)" : "");
        err[errn - 1] = 0;
        free(resp);
        return 0;
    }
    memset(r, 0, sizeof *r);
    ok = osrm_parse(resp, r, err, errn);
    free(resp);
    if (!ok) route_free(r);
    return ok;
}

/* ------------------------------------------------------------------ */
/* road data downloads                                                 */
/* ------------------------------------------------------------------ */
/* Public Overpass servers, tried in this order after the one in Settings when a server is busy or down.
   The main overpass-api.de server is overloaded and bans clients that keep retrying, so each server
   gets one try per request and the program does not loop. */
static const char *const MIRRORS[] = {
    "https://overpass.private.coffee/api/interpreter",
    "https://overpass-api.de/api/interpreter",
    NULL
};

static const char *host_of(const char *url, char *h, int n)
{
    const char *p = strstr(url, "://");
    int i = 0;
    p = p ? p + 3 : url;
    while (*p && *p != '/' && *p != ':' && i < n - 1) h[i++] = *p++;
    h[i] = 0;
    return h;
}

/* one try at one server: 1 ok, 0 = try another server, -1 = stop (the request itself is wrong) */
static int overpass_one(const char *server, const char *form, char **resp, char *err, int errn)
{
    int st = fetch(server, "POST", form, "application/x-www-form-urlencoded", 200000, resp, err, errn);
    if (st < 0) {
        if (!strncmp(err, "no answer", 9)) scopy(err, "no answer", errn);   /* keep the combined message short */
        return 0;
    }
    if (st == 200) return 1;
    _snprintf(err, errn, "HTTP %d%s", st,
              st == 429 ? " (too many requests)" : st == 502 || st == 503 ? " (down or overloaded)" :
              st == 504 ? " (server busy)" : st == 400 ? " (query refused)" : "");
    err[errn - 1] = 0;
    free(*resp); *resp = NULL;
    return (st == 400) ? -1 : 0;
}

/* *server = the server to start with; on success it is left pointing at the one that answered,
   so the next tile of a big download goes straight there */
static int overpass(const char **server, const char *query, char **resp, char *err, int errn)
{
    char *form = (char *)malloc(strlen(query) * 3 + 16), h[80], e1[200], all[400];
    int i, r, tried = 0;
    const char *list[8];
    int nl = 0;
    if (!form) { scopy(err, "out of memory", errn); return 0; }
    if (url_form(query, form, (int)strlen(query) * 3 + 16) < 0) { free(form); scopy(err, "query too long", errn); return 0; }
    list[nl++] = *server;
    for (i = 0; MIRRORS[i] && nl < 7; i++) if (strcmp(MIRRORS[i], *server)) list[nl++] = MIRRORS[i];
    all[0] = 0;
    for (i = 0; i < nl; i++) {
        r = overpass_one(list[i], form, resp, e1, sizeof e1);
        if (r > 0) { *server = list[i]; free(form); return 1; }
        tried++;
        {   size_t l = strlen(all);
            _snprintf(all + l, sizeof all - l, "%s%s: %s", l ? "; " : "", host_of(list[i], h, sizeof h), e1);
            all[sizeof all - 1] = 0; }
        if (r < 0) break;
    }
    free(form);
    _snprintf(err, errn, "map data %s (%s). Try again later, or a smaller area.",
              tried > 1 ? "servers did not answer" : "server did not answer", all);
    err[errn - 1] = 0;
    return 0;
}

static double jnum_after(const char *s, const char *key)
{
    const char *p = strstr(s, key);
    if (!p) return 1e9;
    p = strchr(p, ':');
    return p ? atof(p + 1) : 1e9;
}

/* All roads in a box -> dir\AREAnnn.RDS; or main roads of a named region -> dir\Mxxxxxnn.RDS in 1-degree tiles.
   progress(text) is called between steps. Returns files written, 0 on error. */
int roads_download(const char *server, const char *dir, int mainOnly, const char *region,
                   double s, double w, double n, double e, void (*progress)(const char *), char *err, int errn)
{
    char q[1200], path[300], msg[160], *resp = NULL;
    int files = 0;
    const char *srv = server;
    if (region && region[0]) {
        /* 1. the region's bounding box */
        double bs, bw, bn, be, la, lo;
        int nt, k = 0, total;
        char pre[8];
        int i, j = 0;
        _snprintf(q, sizeof q, "[out:json][timeout:60];relation[\"boundary\"=\"administrative\"][\"name\"=\"%s\"];out bb 1;", region);
        q[sizeof q - 1] = 0;
        if (progress) progress("Finding the region...");
        if (!overpass(&srv, q, &resp, err, errn)) return 0;
        bs = jnum_after(resp, "\"minlat\""); bw = jnum_after(resp, "\"minlon\"");
        bn = jnum_after(resp, "\"maxlat\""); be = jnum_after(resp, "\"maxlon\"");
        free(resp); resp = NULL;
        if (bs > 90 || bn > 90 || bw > 180 || be > 180) { _snprintf(err, errn, "no region called \"%s\" (try the full name, e.g. Colorado)", region); err[errn - 1] = 0; return 0; }
        /* file name prefix: M + up to 5 letters of the region */
        pre[j++] = 'M';
        for (i = 0; region[i] && j < 6; i++) if ((region[i] >= 'A' && region[i] <= 'Z') || (region[i] >= 'a' && region[i] <= 'z'))
            pre[j++] = (char)(region[i] >= 'a' ? region[i] - 32 : region[i]);
        pre[j] = 0;
        total = (int)((-floor(-bn)) - floor(bs)) * (int)((-floor(-be)) - floor(bw));
        if (total > 99) { scopy(err, "that region is too big (more than 99 one-degree tiles)", errn); return 0; }
        for (la = floor(bs); la < bn; la += 1.0)
            for (lo = floor(bw); lo < be; lo += 1.0) {
                double ts = la > bs ? la : bs, tn = la + 1 < bn ? la + 1 : bn, tw = lo > bw ? lo : bw, te = lo + 1 < be ? lo + 1 : be;
                k++;
                _snprintf(msg, sizeof msg, "Main roads: tile %d of %d (downloading)...", k, total);
                msg[sizeof msg - 1] = 0;
                if (progress) progress(msg);
                overpass_query(q, sizeof q, 1, ts, tw, tn, te, NULL);
                if (!overpass(&srv, q, &resp, err, errn)) return files;
                _snprintf(msg, sizeof msg, "Main roads: tile %d of %d (building)...", k, total);
                msg[sizeof msg - 1] = 0;
                if (progress) progress(msg);
                _snprintf(path, sizeof path, "%s%s%02d.RDS", dir, pre, k);
                path[sizeof path - 1] = 0;
                nt = overpass_to_rds(resp, path, err, errn);
                free(resp); resp = NULL;
                if (nt < 0 && strcmp(err, "no roads in this area")) return files;
                if (nt > 0) files++;
            }
        return files;
    }
    /* all roads (or main roads) in the box */
    {
        int seq;
        FILE *f;
        for (seq = 1; seq < 1000; seq++) {
            _snprintf(path, sizeof path, "%sAREA%03d.RDS", dir, seq);
            path[sizeof path - 1] = 0;
            f = fopen(path, "rb");
            if (!f) break;
            fclose(f);
        }
        if (progress) progress("Downloading road data...");
        overpass_query(q, sizeof q, mainOnly, s, w, n, e, NULL);
        if (!overpass(&srv, q, &resp, err, errn)) return 0;
        if (progress) progress("Building the road network...");
        if (overpass_to_rds(resp, path, err, errn) > 0) files = 1;
        free(resp);
    }
    return files;
}

/* load every *.RDS in dir. Returns files loaded (0 = none or error in err) */
static int load_one(const char *dir, const char *nm, int *bad, char *err, int errn)
{
    char path[300], e1[160];
    size_t l = strlen(nm);
    if (l < 5 || nm[l - 4] != '.' || (nm[l - 3] | 32) != 'r' || (nm[l - 2] | 32) != 'd' || (nm[l - 1] | 32) != 's') return 0;
    _snprintf(path, sizeof path, "%s%s", dir, nm);
    path[sizeof path - 1] = 0;
    if (roads_load_file(path, e1, sizeof e1)) return 1;
    (*bad)++;
    _snprintf(err, errn, "%s: %s", nm, e1);
    err[errn - 1] = 0;
    return 0;
}

int roads_load_dir(const char *dir, char *err, int errn)
{
    int n = 0, bad = 0;
    roads_unload();
    err[0] = 0;
#ifdef _WIN32
    {
        WIN32_FIND_DATAA fd;
        char pat[300];
        HANDLE h;
        _snprintf(pat, sizeof pat, "%s*.RDS", dir);
        pat[sizeof pat - 1] = 0;
        h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) { scopy(err, "no road data yet (download some first)", errn); return 0; }
        do n += load_one(dir, fd.cFileName, &bad, err, errn); while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    {
        DIR *d;
        struct dirent *de;
        char dd[280];
        int l;
        scopy(dd, dir, sizeof dd);                    /* opendir wants no trailing slash */
        l = (int)strlen(dd);
        if (l > 1 && (dd[l - 1] == '\\' || dd[l - 1] == '/')) dd[l - 1] = 0;
        d = opendir(dd);
        if (!d) { scopy(err, "no ROADS folder yet (download road data first)", errn); return 0; }
        while ((de = readdir(d)) != NULL) n += load_one(dir, de->d_name, &bad, err, errn);
        closedir(d);
    }
#endif
    if (n && !roads_finish()) { scopy(err, "not enough memory for the road data", errn); roads_unload(); return 0; }
    if (!n && !bad) scopy(err, "no road data yet (download some first)", errn);
    return n;
}
