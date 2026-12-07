/* TAK98 / DOS TAK - routing (route.c) */
#ifndef ROUTE_H
#define ROUTE_H
#include <stdint.h>

/* turn codes (sign = side: + right, - left) */
#define RT_STRAIGHT 0
#define RT_SLIGHT   1
#define RT_TURN     2
#define RT_SHARP    3
#define RT_UTURN    4
#define RT_DEPART   10
#define RT_ARRIVE   11
#define RT_WAYPOINT 12

#define RT_ROAD 1          /* computed along roads */
#define RT_LEGS 2          /* straight legs between waypoints (TAK route, off-road) */

/* road classes in .RDS files */
#define RC_MOTORWAY 0
#define RC_TRUNK 1
#define RC_PRIMARY 2
#define RC_SECONDARY 3
#define RC_TERTIARY 4
#define RC_UNCLASSIFIED 5
#define RC_RESIDENTIAL 6
#define RC_SERVICE 7
#define RC_LINK 8
#define RC_COUNT 9

typedef struct { double lat, lon; char name[32]; } RTPT;
typedef struct {
    double lat, lon;       /* where the maneuver is */
    double at;             /* meters from the start along the route */
    double distM;          /* length of the stretch after it */
    int    turn;           /* RT_* */
    char   text[112];      /* "Turn left onto Main Street" */
    char   road[64];
} RTSTEP;
typedef struct {
    int     kind;          /* RT_ROAD / RT_LEGS */
    char    name[48], uid[64], source[12];   /* source: online / offline / legs */
    double *pts; int npts, capPts;           /* line to draw and follow: lat,lon pairs */
    RTSTEP *steps; int nsteps, capSteps;
    RTPT   *wp; int nwp;                     /* waypoints (legs) */
    double *cum;                             /* meters from start at each point */
    double  totalM, totalS;
    double  progress; int progressSeg;       /* following */
    double  destLat, destLon; char destName[48];
} ROUTE;

void route_free(ROUTE *r);
/* map tiles along a line (lat,lon pairs): every tile of zoom z0..z1 within bufKm of it.
   add(z, x, y, ctx) is called once per tile (may be NULL to just count).
   Returns the number of tiles, or -1 when there are more than max. */
long route_tiles(const double *pts, int n, double bufKm, int z0, int z1, long max,
                 void (*add)(int z, int x, int y, void *ctx), void *ctx);
/* online (OSRM) */
void osrm_path(char *out, int n, double la1, double lo1, double la2, double lo2);
int  osrm_parse(const char *json, ROUTE *r, char *err, int errn);
/* offline road data */
int  roads_load_file(const char *path, char *err, int errn);
int  roads_finish(void);
void roads_unload(void);
int  roads_loaded(void);
int  roads_files(void);
int  roads_edges(void);
int  roads_route(double la1, double lo1, double la2, double lo2, ROUTE *r, char *err, int errn);
void overpass_query(char *out, int n, int mainOnly, double s, double w, double nn, double e, const char *region);
int  url_form(const char *in, char *out, int n);
int  overpass_to_rds(const char *json, const char *outPath, char *err, int errn);
/* waypoint routes and TAK routes */
int  route_from_points(ROUTE *r, const double *pts, int n, const char *const *names, const char *routeName);
int  route_cot(const ROUTE *r, const char *uid, const char *myUid, const char *myCs, const char *timeNow, const char *timeStale,
               int driving, char *out, int max);
/* network (roaddl.c) */
int  osrm_fetch(const char *base, double la1, double lo1, double la2, double lo2, ROUTE *r, char *err, int errn);
int  roads_download(const char *server, const char *dir, int mainOnly, const char *region,
                    double s, double w, double n, double e, void (*progress)(const char *), char *err, int errn);
int  roads_load_dir(const char *dir, char *err, int errn);
/* following */
/* network (roaddl.c) */
int  osrm_fetch(const char *base, double la1, double lo1, double la2, double lo2, ROUTE *r, char *err, int errn);
int  roads_download(const char *server, const char *dir, int mainOnly, const char *region,
                    double s, double w, double n, double e, void (*progress)(const char *), char *err, int errn);
int  roads_load_dir(const char *dir, char *err, int errn);
void route_follow(ROUTE *r, double la, double lo, int *nextStep, double *toStepM, double *offRouteM, double *leftM);
void route_reset_progress(ROUTE *r);
void route_point_at(const ROUTE *r, double at, double *la, double *lo);
#endif
