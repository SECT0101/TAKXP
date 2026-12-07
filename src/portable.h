/* TAK98 - portable core (no Windows UI): math, geo, CoT, overlays, connections */
#ifndef TAKXP_PORTABLE_H
#define TAKXP_PORTABLE_H

#define __USE_MINGW_ANSI_STDIO 0
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_NAME  "TAKXP"        /* file names, User-Agent */
#define APP_TITLE "TAK XP"       /* shown to the user */
#define APP_VER  "1.0.0"
#define PI 3.14159265358979323846

/* ---------- math: x87 on Win98 (no libm needed), libm elsewhere ---------- */
#ifdef _WIN32
static __inline double m_sin(double x)  { double r; __asm__("fsin"  : "=t"(r) : "0"(x)); return r; }
static __inline double m_cos(double x)  { double r; __asm__("fcos"  : "=t"(r) : "0"(x)); return r; }
static __inline double m_sqrt(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
static __inline double m_atan2(double y, double x)
{ double r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
static __inline double m_log(double x)
{ double r; __asm__("fldln2; fxch; fyl2x" : "=t"(r) : "0"(x)); return r; }
static __inline double m_tan(double x)
{ double r; __asm__("fptan; fstp %%st(0)" : "=t"(r) : "0"(x)); return r; }
static __inline double m_exp(double x)
{
    double r;
    __asm__("fldl2e\n\tfmulp\n\tfld %%st(0)\n\tfrndint\n\tfxch\n\tfsub %%st(1), %%st\n\t"
            "f2xm1\n\tfld1\n\tfaddp\n\tfscale\n\tfstp %%st(1)" : "=t"(r) : "0"(x));
    return r;
}
static __inline double m_floor(double x) { double t = (double)(long long)x; return t > x ? t - 1.0 : t; }
static __inline double m_fabs(double x) { return x < 0 ? -x : x; }
#define sin   m_sin
#define cos   m_cos
#define sqrt  m_sqrt
#define atan2 m_atan2
#define floor m_floor
#define log   m_log
#define exp   m_exp
#define tan   m_tan
#define fabs  m_fabs
#else
#include <math.h>
#endif
double  pdouble(const char *s, char **end);   /* exact, locale-free strtod */
#undef  atof
#define atof(s) pdouble((s), NULL)

void    scopy(char *d, const char *s, int n);
void    xesc(const char *s, char *out, int n);
void    xunesc(char *s);
int     parse_iso(const char *s, double *secs);
void    iso_from_unix(double secs, char *out);

/* ---------- geo ---------- */
void    dist_brg(double la1, double lo1, double la2, double lo2, double *km, double *brg);
void    dest_point(double lat, double lon, double brg, double km, double *la2, double *lo2);
void    merc_world(double lat, double lon, int z, double *wx, double *wy);  /* pixels at zoom z */
void    merc_latlon(double wx, double wy, int z, double *lat, double *lon);
void    to_mgrs(double lat, double lon, char *out);                          /* "13S DD 12345 67890" */
const char *compass8(double brg);
void    fmt_dist(double km, int miles, char *out);
int     mgrs_to_ll(const char *s, double *lat, double *lon);              /* 1 = ok */
int     parse_coord(const char *s, double *lat, double *lon);             /* MGRS or decimal */
int     point_in_poly(double lat, double lon, const double *pts, int n);  /* lat,lon pairs */

/* ---------- CoT ---------- */
typedef struct {
    char   uid[96], type[40], how[16], cs[48], team[20], role[24], endpoint[48];
    double lat, lon, hae, course, speed;
    int    haspt, hastrack;
    long   staleSecs;
    char   chatFrom[48], chatRoom[64], chatId[96], chatText[512];
    char   linkUid[96], emergency[48], remarks[256];
    int    emergCancel;
    char   iconPath[160];                     /* <usericon iconsetpath> */
    unsigned long color;                      /* <color argb>, 0 = none (ARGB) */
    int    hasColor;
    char   fsUrl[400], fsFile[128], fsName[96], fsSha[72], fsFrom[48];   /* <fileshare> */
    long   fsSize;
    /* drawings: u-d-f, u-d-r, u-d-c-c, b-m-r, u-rb-a */
#define MAXSP 200
    double spts[MAXSP * 2];                   /* lat, lon pairs from <link point=...> */
    int    nsp;
    double ellMajor, ellMinor, rbRange, rbBearing;
    unsigned long stroke, fill;
    int    hasStroke, hasFill, hasEllipse, hasRB;
    double strokeW;
    char   video[256], videoName[64];             /* <__video> feed */
    char   mission[96];                           /* <mission name> (Data Sync change notices) */
} EVT;

int     parse_xml_event(const char *buf, EVT *e);
int     pb_takmsg(const unsigned char *v, int len, EVT *e);
int     pb_varint(const unsigned char **p, const unsigned char *end, unsigned long long *v);
void    make_guid(char *out);

/* ---------- overlays (KML / KMZ / data packages / CoT files) ---------- */
#define OV_POINT 0
#define OV_LINE  1
#define OV_POLY  2
typedef struct {
    int     kind, npts;
    double *pts;              /* lat, lon pairs */
    char    name[64];
    unsigned long color;      /* 0x00BBGGRR, 0xFFFFFFFF = default */
} OVITEM;
typedef void (*ov_add_fn)(void *ctx, const OVITEM *it);
typedef void (*ov_cot_fn)(void *ctx, const char *xml);
/* zip helpers */
typedef int (*zip_name_fn)(void *ctx, const char *name);
int     zip_is(const unsigned char *d, int n);
int     zip_names(const unsigned char *d, int n, zip_name_fn fn, void *ctx);
unsigned char *zip_get(const unsigned char *d, int n, const char *name, int *outLen);  /* exact or case-insensitive */
/* xml helpers (cot.c) */
const char *xml_tag(const char *s, const char *tag);
int     xml_attr(const char *tag, const char *name, char *out, int n);

/* TAK Server data package search results (pkg.c) */
typedef struct { char name[128], hash[80], user[64], date[32], mime[64]; long size; } PKGINFO;
int     parse_pkg_search(const char *json, PKGINFO *out, int max);

/* TAK Server channels (groups): GET /Marti/api/groups/all?useCache=true, PUT /Marti/api/groups/active (pkg.c) */
typedef struct { char name[96], desc[96]; int out, active; char raw[512]; } CHANINFO;   /* raw = server's JSON object */
int     parse_groups(const char *json, CHANINFO *out, int max);
int     build_groups_put(const CHANINFO *g, int n, char *out, int outn);   /* JSON array with our active flags */
/* TAK Server Data Sync missions (/Marti/api/missions) */
typedef struct { char name[96], desc[128], creator[64], tool[24]; int nuids, ncontents, locked; } MISSIONINFO;
typedef struct { char hash[80], name[128]; long size; } MCONTENT;
int     parse_missions(const char *json, MISSIONINFO *out, int max);
int     parse_mission_contents(const char *json, MCONTENT *out, int max);

int     ov_load_buffer(const char *name, const unsigned char *d, int n, ov_add_fn add, ov_cot_fn cot, void *ctx);

/* ---------- connections: plain TCP or TLS (BearSSL) ---------- */
typedef struct CONN CONN;
typedef struct {
    int   tls;               /* 0 plain, 1 TLS */
    int   verifyName;        /* check server name against certificate */
    int   insecure;          /* accept any server certificate */
    const char *caFile;      /* extra trust anchor(s), PEM; NULL = built-in roots only */
    const char *certFile;    /* client certificate chain, PEM (optional) */
    const char *keyFile;     /* client private key, PEM (optional) */
    int   connectTimeoutMs;
    int   readTimeoutMs;     /* HTTP answers: 0 = 30 s */
} CONNOPT;
int     conn_global_init(void);
void    conn_add_entropy(const void *d, int n);
CONN   *conn_open(const char *host, int port, const CONNOPT *o, char *err, int errn);
int     conn_write(CONN *c, const void *d, int n);                 /* all or -1 */
int     conn_read(CONN *c, void *d, int n, int timeoutMs);         /* >0 bytes, 0 timeout, -1 closed/error */
void    conn_close(CONN *c);
const char *conn_last_error(CONN *c);

/* HTTP GET over a (kept-alive) connection. Returns status, body in *body (malloc). */
int     http_get(CONN *c, const char *host, const char *path, unsigned char **body, int *blen, int *keepAlive);
void    sha256_hex(const void *d, int n, char *out65);
int     url_split(const char *url, int *tls, char *host, int hn, int *port, char *path, int pn);

/* generic HTTP request (method GET/POST/PUT), optional body */
int     http_request(CONN *c, const char *method, const char *host, const char *path, const char *ctype,
                     const unsigned char *body, int blen, unsigned char **resp, int *rlen, int *keepAlive);
int     http_request_ex(CONN *c, const char *method, const char *host, const char *path, const char *ctype,
                        const char *extra, const unsigned char *body, int blen,
                        unsigned char **resp, int *rlen, int *keepAlive);
int     conn_random(void *out, size_t n);                           /* key-grade random bytes */
int     conn_cert_days_left(const char *pemFile, long *daysLeft);   /* client cert expiry */

/* TAK Server certificate enrollment (enroll.c) */
int     enroll_parse_config(const char *xml, char names[][2][64], int max);
int     enroll_make_csr(const char *user, char names[][2][64], int nn, char **csrPem, char **keyPem, char *err, int errn);
int     enroll_parse_result(const char *json, char **certPem, char **caPem);
typedef struct {
    char host[128]; int port; char user[96], pass[96], uid[64];
    char caFile[260];          /* empty = trust the server for this one enrollment */
    int  verifyName;
    char outDir[260];          /* ends with a slash, or empty for the current folder */
} ENROLLOPT;
int     enroll_run(const ENROLLOPT *o, void (*progress)(int step), char *err, int errn);

/* zip writer (stored) */
typedef struct { unsigned char *buf; int len, cap, n; unsigned char *cd; int cdlen, cdcap; } ZIPW;
unsigned long crc32_buf(const unsigned char *d, int n);
void    zipw_add(ZIPW *z, const char *name, const unsigned char *d, int n);
unsigned char *zipw_finish(ZIPW *z, int *len);                            /* frees internals */

/* packet radio: KISS + AX.25 UI frames, compact CoT */
typedef struct { unsigned char buf[1200]; int len, esc, in; } KISSDEC;
int     kiss_frame(const char *src, const char *dst, const char *path, const unsigned char *info, int ilen,
                   unsigned char *out, int outMax);
int     kiss_feed(KISSDEC *k, unsigned char c, unsigned char **frame, int *flen);   /* 1 = frame ready */
int     ax25_parse(const unsigned char *f, int n, char *src, char *dst, const unsigned char **info, int *ilen);
int     radio_parse(const char *info, int ilen, EVT *e, char *msgid, int midn);       /* compact or XML */

/* filesystem helper implemented per platform */
unsigned char *read_file(const char *path, int *len);

#endif
