/* TAK98 - text, time, geo helpers (portable) */
#include "portable.h"

double pdouble(const char *s, char **end)
{
    static const double P10[] = { 1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                  1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18 };
    const char *p = s;
    double v = 0;
    int neg = 0, dig = 0, nd = 0, frac = 0, ex = 0, eneg = 0;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p == '-' || *p == '+') neg = (*p++ == '-');
    while (*p >= '0' && *p <= '9') {
        if (nd < 18) { v = v * 10 + (*p - '0'); if (v) nd++; } else frac--;
        p++; dig = 1;
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            if (nd < 18) { v = v * 10 + (*p - '0'); frac++; if (v) nd++; }
            p++; dig = 1;
        }
    }
    if (dig && (*p == 'e' || *p == 'E')) {
        const char *q = p + 1;
        if (*q == '-' || *q == '+') eneg = (*q++ == '-');
        if (*q >= '0' && *q <= '9') {
            while (*q >= '0' && *q <= '9') { if (ex < 1000) ex = ex * 10 + (*q - '0'); q++; }
            frac += eneg ? ex : -ex;
            p = q;
        }
    }
    while (frac > 18)  { v /= 1e18; frac -= 18; }
    while (frac < -18) { v *= 1e18; frac += 18; }
    if (frac > 0) v /= P10[frac]; else if (frac < 0) v *= P10[-frac];
    if (end) *end = (char *)(dig ? p : s);
    return neg ? -v : v;
}

void scopy(char *d, const char *s, int n)
{
    int i = 0;
    if (n <= 0) return;
    while (s && s[i] && i < n - 1) { d[i] = s[i]; i++; }
    d[i] = 0;
}

void xesc(const char *s, char *out, int n)
{
    int o = 0;
    for (; *s && o < n - 7; s++) {
        const char *r = NULL;
        switch (*s) {
        case '&': r = "&amp;"; break;
        case '<': r = "&lt;"; break;
        case '>': r = "&gt;"; break;
        case '"': r = "&quot;"; break;
        case '\'': r = "&apos;"; break;
        }
        if (r) { while (*r) out[o++] = *r++; }
        else if ((unsigned char)*s >= 32) out[o++] = *s;
    }
    out[o] = 0;
}

void xunesc(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '&') {
            if (!strncmp(r, "&amp;", 5))  { *w++ = '&';  r += 5; continue; }
            if (!strncmp(r, "&lt;", 4))   { *w++ = '<';  r += 4; continue; }
            if (!strncmp(r, "&gt;", 4))   { *w++ = '>';  r += 4; continue; }
            if (!strncmp(r, "&quot;", 6)) { *w++ = '"';  r += 6; continue; }
            if (!strncmp(r, "&apos;", 6)) { *w++ = '\''; r += 6; continue; }
            if (!strncmp(r, "&#10;", 5))  { *w++ = ' ';  r += 5; continue; }
            if (!strncmp(r, "&#13;", 5))  { r += 5; continue; }
        }
        *w++ = *r++;
    }
    *w = 0;
}

static long days_from_civil(int Y, int M, int D)
{
    long era; unsigned yoe, doy, doe;
    Y -= (M <= 2);
    era = (Y >= 0 ? Y : Y - 399) / 400;
    yoe = (unsigned)(Y - era * 400);
    doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long)doe - 719468;
}

int parse_iso(const char *s, double *secs)
{
    int Y = 0, M = 0, D = 0, h = 0, m = 0, i;
    double sec = 0;
    const char *p = s;
    /* manual parse: YYYY-MM-DDThh:mm:ss(.fff)Z */
    for (i = 0; i < 4; i++) { if (*p < '0' || *p > '9') return 0; Y = Y * 10 + (*p++ - '0'); }
    if (*p++ != '-') return 0;
    M = (p[0] - '0') * 10 + (p[1] - '0'); p += 2;
    if (*p++ != '-') return 0;
    D = (p[0] - '0') * 10 + (p[1] - '0'); p += 2;
    if (*p != 'T' && *p != ' ') return 0;
    p++;
    h = (p[0] - '0') * 10 + (p[1] - '0'); p += 2;
    if (*p++ != ':') return 0;
    m = (p[0] - '0') * 10 + (p[1] - '0'); p += 2;
    if (*p == ':') sec = pdouble(p + 1, NULL);
    if (M < 1 || M > 12 || D < 1 || D > 31) return 0;
    *secs = days_from_civil(Y, M, D) * 86400.0 + h * 3600.0 + m * 60.0 + sec;
    return 1;
}

void iso_from_unix(double secs, char *out)
{
    long days = (long)floor(secs / 86400.0), z, era, doe, yoe, y, doy, mp, d, m;
    double rem = secs - days * 86400.0;
    int hh, mm, ss, ms;
    z = days + 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
    hh = (int)(rem / 3600); rem -= hh * 3600;
    mm = (int)(rem / 60);   rem -= mm * 60;
    ss = (int)rem;          ms = (int)((rem - ss) * 1000);
    sprintf(out, "%04ld-%02ld-%02ldT%02d:%02d:%02d.%03dZ", y, m, d, hh, mm, ss, ms);
}

/* ---------------- geo ---------------- */
void dist_brg(double la1, double lo1, double la2, double lo2, double *km, double *brg)
{
    double r = PI / 180.0, p1 = la1 * r, p2 = la2 * r, dp = (la2 - la1) * r, dl = (lo2 - lo1) * r;
    double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    double y, x, b;
    if (a > 1) a = 1;
    *km = 6371.0088 * 2 * atan2(sqrt(a), sqrt(1 - a));
    y = sin(dl) * cos(p2);
    x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
    b = atan2(y, x) / r;
    if (b < 0) b += 360.0;
    *brg = b;
}

void dest_point(double lat, double lon, double brg, double km, double *la2, double *lo2)
{
    double r = PI / 180.0, d = km / 6371.0088, p1 = lat * r, l1 = lon * r, t = brg * r;
    double sp2 = sin(p1) * cos(d) + cos(p1) * sin(d) * cos(t);
    double p2 = atan2(sp2, sqrt(1 - sp2 * sp2));
    double l2 = l1 + atan2(sin(t) * sin(d) * cos(p1), cos(d) - sin(p1) * sp2);
    *la2 = p2 / r;
    *lo2 = l2 / r;
    while (*lo2 > 180) *lo2 -= 360;
    while (*lo2 < -180) *lo2 += 360;
}

void merc_world(double lat, double lon, int z, double *wx, double *wy)
{
    double size = 256.0 * (double)(1L << z), s, la;
    if (lat > 85.0511) lat = 85.0511;
    if (lat < -85.0511) lat = -85.0511;
    la = lat * PI / 180.0;
    s = sin(la);
    *wx = (lon + 180.0) / 360.0 * size;
    *wy = (0.5 - log((1 + s) / (1 - s)) / (4 * PI)) * size;
}

void merc_latlon(double wx, double wy, int z, double *lat, double *lon)
{
    double size = 256.0 * (double)(1L << z);
    double n = PI - 2.0 * PI * wy / size, e = exp(n);
    *lon = wx / size * 360.0 - 180.0;
    *lat = 180.0 / PI * atan2(0.5 * (e - 1.0 / e), 1.0);   /* atan(sinh(n)) */
}

const char *compass8(double b)
{
    static const char *n[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    int i = (int)((b + 22.5) / 45.0);
    return n[((i % 8) + 8) % 8];
}

void fmt_dist(double km, int miles, char *out)
{
    if (miles) {
        double mi = km * 0.621371;
        if (mi < 0.2) sprintf(out, "%.0f ft", mi * 5280.0);
        else if (mi < 100) sprintf(out, "%.2f mi", mi);
        else sprintf(out, "%.0f mi", mi);
    } else {
        if (km < 1) sprintf(out, "%.0f m", km * 1000.0);
        else if (km < 100) sprintf(out, "%.2f km", km);
        else sprintf(out, "%.0f km", km);
    }
}

/* WGS84 lat/lon -> MGRS (1 m precision), valid 80S..84N */
void to_mgrs(double lat, double lon, char *out)
{
    static const char *LATB = "CDEFGHJKLMNPQRSTUVWXX";
    static const char *SET_COL[] = { "ABCDEFGH", "JKLMNPQR", "STUVWXYZ" };
    static const char *ROW = "ABCDEFGHJKLMNPQRSTUV";
    double a = 6378137.0, f = 1 / 298.257223563, e2 = f * (2 - f), ep2 = e2 / (1 - e2), k0 = 0.9996;
    double r = PI / 180.0, la = lat * r, N, T, C, A, M, x, y, lo0;
    int zone, band, set, col, row;
    long e100, n100;
    if (lat < -80 || lat > 84) { strcpy(out, "(outside MGRS)"); return; }
    zone = (int)floor((lon + 180) / 6) + 1;
    if (zone > 60) zone = 60;
    if (lat >= 56 && lat < 64 && lon >= 3 && lon < 12) zone = 32;
    if (lat >= 72 && lat < 84) {
        if (lon >= 0 && lon < 9) zone = 31; else if (lon >= 9 && lon < 21) zone = 33;
        else if (lon >= 21 && lon < 33) zone = 35; else if (lon >= 33 && lon < 42) zone = 37;
    }
    lo0 = ((zone - 1) * 6 - 180 + 3) * r;
    N = a / sqrt(1 - e2 * sin(la) * sin(la));
    T = tan(la) * tan(la);
    C = ep2 * cos(la) * cos(la);
    A = cos(la) * (lon * r - lo0);
    M = a * ((1 - e2 / 4 - 3 * e2 * e2 / 64 - 5 * e2 * e2 * e2 / 256) * la
           - (3 * e2 / 8 + 3 * e2 * e2 / 32 + 45 * e2 * e2 * e2 / 1024) * sin(2 * la)
           + (15 * e2 * e2 / 256 + 45 * e2 * e2 * e2 / 1024) * sin(4 * la)
           - (35 * e2 * e2 * e2 / 3072) * sin(6 * la));
    x = k0 * N * (A + (1 - T + C) * A * A * A / 6 + (5 - 18 * T + T * T + 72 * C - 58 * ep2) * A * A * A * A * A / 120) + 500000.0;
    y = k0 * (M + N * tan(la) * (A * A / 2 + (5 - T + 9 * C + 4 * C * C) * A * A * A * A / 24
             + (61 - 58 * T + T * T + 600 * C - 330 * ep2) * A * A * A * A * A * A / 720));
    if (lat < 0) y += 10000000.0;
    band = (int)floor((lat + 80) / 8);
    if (band > 20) band = 20;
    set = (zone - 1) % 3;
    col = (int)floor(x / 100000) - 1;
    row = ((int)floor(y / 100000)) % 20;
    if (zone % 2 == 0) row = (row + 5) % 20;
    e100 = (long)floor(x) % 100000;
    n100 = (long)floor(y) % 100000;
    if (col < 0) col = 0;
    if (col > 7) col = 7;
    sprintf(out, "%d%c %c%c %05ld %05ld", zone, LATB[band], SET_COL[set][col], ROW[row], e100, n100);
}

unsigned char *read_file(const char *path, int *len)
{
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *d;
    *len = 0;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64L * 1024 * 1024) { fclose(f); return NULL; }
    d = (unsigned char *)malloc(n + 1);
    if (d && fread(d, 1, n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    if (d) { d[n] = 0; *len = (int)n; }
    return d;
}

/* ---------- MGRS -> lat/lon (WGS84) ---------- */
static void utm_to_ll(int zone, int north, double E, double N, double *lat, double *lon)
{
    double a = 6378137.0, f = 1 / 298.257223563, e2 = f * (2 - f), ep2 = e2 / (1 - e2), k0 = 0.9996;
    double e1 = (1 - sqrt(1 - e2)) / (1 + sqrt(1 - e2));
    double x = E - 500000.0, y = north ? N : N - 10000000.0;
    double M = y / k0, mu = M / (a * (1 - e2 / 4 - 3 * e2 * e2 / 64 - 5 * e2 * e2 * e2 / 256));
    double p1 = mu + (3 * e1 / 2 - 27 * e1 * e1 * e1 / 32) * sin(2 * mu) + (21 * e1 * e1 / 16 - 55 * e1 * e1 * e1 * e1 / 32) * sin(4 * mu)
              + (151 * e1 * e1 * e1 / 96) * sin(6 * mu) + (1097 * e1 * e1 * e1 * e1 / 512) * sin(8 * mu);
    double sp = sin(p1), cp = cos(p1), tp = sp / cp;
    double N1 = a / sqrt(1 - e2 * sp * sp), T1 = tp * tp, C1 = ep2 * cp * cp;
    double R1 = a * (1 - e2) / ((1 - e2 * sp * sp) * sqrt(1 - e2 * sp * sp)), D = x / (N1 * k0);
    double la = p1 - (N1 * tp / R1) * (D * D / 2 - (5 + 3 * T1 + 10 * C1 - 4 * C1 * C1 - 9 * ep2) * D * D * D * D / 24
              + (61 + 90 * T1 + 298 * C1 + 45 * T1 * T1 - 252 * ep2 - 3 * C1 * C1) * D * D * D * D * D * D / 720);
    double lo = (D - (1 + 2 * T1 + C1) * D * D * D / 6 + (5 - 2 * C1 + 28 * T1 - 3 * C1 * C1 + 8 * ep2 + 24 * T1 * T1) * D * D * D * D * D / 120) / cp;
    *lat = la * 180.0 / PI;
    *lon = (zone - 1) * 6 - 180 + 3 + lo * 180.0 / PI;
}

int mgrs_to_ll(const char *s, double *lat, double *lon)
{
    static const char *LATB = "CDEFGHJKLMNPQRSTUVWX";
    static const char *SET_COL[] = { "ABCDEFGH", "JKLMNPQR", "STUVWXYZ" };
    static const char *ROW = "ABCDEFGHJKLMNPQRSTUV";
    char c[40];
    int i, k = 0, zone, band, col, row, digits, half;
    double e100, n100, bandLat, minN, E, N, la, lo;
    const char *pb, *pc, *pr;
    for (i = 0; s[i] && k < 39; i++) {
        char ch = s[i];
        if (ch == ' ' || ch == '\t') continue;
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        c[k++] = ch;
    }
    c[k] = 0;
    i = 0; zone = 0;
    while (c[i] >= '0' && c[i] <= '9' && i < 2) zone = zone * 10 + (c[i++] - '0');
    if (zone < 1 || zone > 60) return 0;
    pb = c[i] ? strchr(LATB, c[i]) : NULL;
    if (!pb) return 0;
    band = (int)(pb - LATB);
    pc = c[i + 1] ? strchr(SET_COL[(zone - 1) % 3], c[i + 1]) : NULL;
    pr = c[i + 2] ? strchr(ROW, c[i + 2]) : NULL;
    if (!pc || !pr) return 0;
    col = (int)(pc - SET_COL[(zone - 1) % 3]) + 1;
    row = (int)(pr - ROW);
    i += 3;
    digits = (int)strlen(c + i);
    if (digits % 2 || digits > 10) return 0;
    for (k = i; c[k]; k++) if (c[k] < '0' || c[k] > '9') return 0;
    half = digits / 2;
    e100 = n100 = 0;
    for (k = 0; k < half; k++) { e100 = e100 * 10 + (c[i + k] - '0'); n100 = n100 * 10 + (c[i + half + k] - '0'); }
    for (k = half; k < 5; k++) { e100 *= 10; n100 *= 10; }
    if (half < 5) { double cell = 1; for (k = half; k < 5; k++) cell *= 10; e100 += cell / 2; n100 += cell / 2; }   /* center of cell */
    E = col * 100000.0 + e100;
    if (zone % 2 == 0) row = (row - 5 + 20) % 20;
    N = row * 100000.0 + n100;
    /* row letters repeat every 2000 km: lift N up to the latitude band */
    bandLat = -80 + band * 8;
    {
        double a = 6378137.0, f = 1 / 298.257223563, e2 = f * (2 - f), k0 = 0.9996, la0 = bandLat * PI / 180.0;
        double M0 = a * ((1 - e2 / 4 - 3 * e2 * e2 / 64 - 5 * e2 * e2 * e2 / 256) * la0
                  - (3 * e2 / 8 + 3 * e2 * e2 / 32 + 45 * e2 * e2 * e2 / 1024) * sin(2 * la0)
                  + (15 * e2 * e2 / 256 + 45 * e2 * e2 * e2 / 1024) * sin(4 * la0)
                  - (35 * e2 * e2 * e2 / 3072) * sin(6 * la0));
        minN = k0 * M0 + (bandLat < 0 ? 10000000.0 : 0) - 150000.0;   /* band edge, with slack off-meridian */
        while (N < minN) N += 2000000.0;
    }
    utm_to_ll(zone, bandLat >= 0, E, N, &la, &lo);
    *lat = la; *lon = lo;
    return 1;
}

int parse_coord(const char *s, double *lat, double *lon)
{
    char *e;
    double a, b;
    const char *p = s;
    int negA = 0, negB = 0;
    while (*p == ' ') p++;
    if ((*p >= '0' && *p <= '9') && (p[1] >= 'A' || (p[1] >= '0' && p[1] <= '9' && p[2] >= 'A'))) {
        /* looks like MGRS: digits then a letter */
        int i = 0;
        while (p[i] >= '0' && p[i] <= '9') i++;
        if (i >= 1 && i <= 2 && ((p[i] >= 'A' && p[i] <= 'Z') || (p[i] >= 'a' && p[i] <= 'z'))) return mgrs_to_ll(p, lat, lon);
    }
    if (*p == 'N' || *p == 'n') p++; else if (*p == 'S' || *p == 's') { negA = 1; p++; }
    a = pdouble(p, &e);
    if (e == p) return 0;
    p = e;
    while (*p == ' ' || *p == ',' || *p == '\xB0') p++;
    if (*p == 'N' || *p == 'n') { p++; while (*p == ' ' || *p == ',') p++; }
    else if (*p == 'S' || *p == 's') { negA = 1; p++; while (*p == ' ' || *p == ',') p++; }
    if (*p == 'E' || *p == 'e') p++; else if (*p == 'W' || *p == 'w') { negB = 1; p++; }
    b = pdouble(p, &e);
    if (e == p) return 0;
    p = e;
    while (*p == ' ' || *p == '\xB0') p++;
    if (*p == 'W' || *p == 'w') negB = 1;
    if (negA) a = -fabs(a);
    if (negB) b = -fabs(b);
    if (a < -90 || a > 90 || b < -180 || b > 180) return 0;
    *lat = a; *lon = b;
    return 1;
}

int point_in_poly(double lat, double lon, const double *pts, int n)
{
    int i, j, in = 0;
    for (i = 0, j = n - 1; i < n; j = i++) {
        double yi = pts[i * 2], xi = pts[i * 2 + 1], yj = pts[j * 2], xj = pts[j * 2 + 1];
        if (((yi > lat) != (yj > lat)) && (lon < (xj - xi) * (lat - yi) / (yj - yi) + xi)) in = !in;
    }
    return in;
}
