/* TAK98 - Windows side shared declarations */
#ifndef TAKXP_H
#define TAKXP_H
#define WINVER       0x0400
#define _WIN32_WINNT 0x0400
#define _WIN32_IE    0x0400
#include "portable.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include "resource.h"

#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL 0x020A
#endif
#ifndef INADDR_NONE
#define INADDR_NONE 0xffffffff
#endif

/* window messages */
#define WM_SOCK_SA     (WM_USER + 10)
#define WM_SOCK_CHAT   (WM_USER + 11)
#define WM_STREAM_DATA (WM_USER + 12)   /* wp=len, lp=malloc'd buffer */
#define WM_STREAM_STATE (WM_USER + 13)  /* wp=state, lp=malloc'd error text or 0 */
#define WM_TILE_READY  (WM_USER + 14)   /* lp=TILEMSG* */
#define WM_SOCK_DM     (WM_USER + 15)   /* listener on 4242 */
#define WM_SOCK_DMC    (WM_USER + 16)   /* accepted direct-message sockets */
#define WM_BULK_STATE  (WM_USER + 17)
#define WM_DM_RESULT   (WM_USER + 18)   /* wp=ok, lp=malloc'd text */
#define WM_FETCH_DONE  (WM_USER + 19)   /* lp=JOBRES* */
#define WM_PKG_OFFER   (WM_USER + 20)
#define WM_SOCK_HTTPD  (WM_USER + 21)
#define WM_CHAN_DONE   (WM_USER + 22)   /* lp=CHRES* (channels) */
#define WM_ENROLL_STEP (WM_USER + 23)   /* wp=step */
#define WM_ENROLL_DONE (WM_USER + 24)   /* lp=ENRES* */
#define WM_ROUTE_DONE  (WM_USER + 25)   /* lp=RRES* */
#define WM_APP_COLS    (WM_USER + 40)   /* list columns moved or resized: save them */
#define WM_ROADS_STEP  (WM_USER + 26)   /* lp=malloc'd text */
#define WM_MISSION_DONE (WM_USER + 28)  /* lp=MRES* (missions) */
#define WM_ROADS_DONE  (WM_USER + 27)   /* wp=files, lp=malloc'd text */
#define ROUTE_SERVER_DEFAULT   "https://router.project-osrm.org"
#define MAPDATA_SERVER_DEFAULT "https://overpass.private.coffee/api/interpreter"
#define MAPDATA_SERVER_OLD     "https://overpass-api.de/api/interpreter"

#define SA_GROUP    "239.2.3.1"
#define SA_PORT     6969
#define CHAT_GROUP  "224.10.10.1"
#define CHAT_PORT   17012
#define DM_PORT     4242
#define ALLCHAT     "All Chat Rooms"

#define MAXC        400
#define TRAIL_SELF  1500
#define TRAIL_OTHER 120

typedef struct {
    char   callsign[40], team[20], role[24], uid[48], device[40];
    int    mesh, tcp, tls, port, gps, baud, interval, miles, ttl;
    char   host[128], com[8], iface[20];
    double lat, lon;
    char   caFile[MAX_PATH], certFile[MAX_PATH], keyFile[MAX_PATH];
    int    verifyName, insecure;
    int    layer, tileMode;
    char   proxyUrl[256];
    char   mapimg[MAX_PATH];
    double mapN, mapS, mapW, mapE;
    int    sounds, logCot, bigButtons, night, follow, trackUp, rings, trails, removeMin;
    int    mapLabels;                    /* 0 all, 1 auto (no overlaps), 2 off */
    char   listCols[160];                /* list columns in order with widths, "cs:82,team:62,..." */
    int    theme;             /* 0 light (Windows colors), 1 dark; night mode overrides with red */
    int    listTab;           /* 0 contacts, 1 map items */
#define A_USER   0            /* alert kinds for alert_sound() and the Alerts dialog */
#define A_CHAT   1
#define A_ALERT  2
#define A_FENCE  3
#define A_ARRIVE 4
#define A_PKG    5
#define A_COUNT  6
    int    snd[A_COUNT];      /* sound on for this kind */
    char   wav[A_COUNT][MAX_PATH];   /* own WAV file, empty = Windows beep */
    int    alertRepeat;       /* repeat the emergency sound until acknowledged */
    int    fenceAll;          /* geofence alerts for map items too, not just TAK users */
    int    routeMode;         /* 0 automatic (online, else offline), 1 online only, 2 offline only */
    char   routeServer[160], mapDataServer[160];
    int    routeDriving;      /* routes I make: driving (1) or on foot (0) */
    int    zoom, showList, showChat;
    int    apiPort, apiTls, listW, chatH;
    int    gpsClock, gateway, gatewayAll, geofence, hydro, pkgPort;
    int    radioOn, radioBaud, radioHam, radioInterval, radioFormat, radioKissInit;
    char   radioCom[8], radioCall[16], radioDest[12], radioPath[40];
    double cLat, cLon;
    int    smooth;                   /* anti-aliased map lines (GDI+) */
    int    tablet;                   /* tablet mode: quick replies + keyboard button, big buttons */
    char   quick[300];               /* quick replies, separated by | */
    int    meshtOn, meshtChan, meshtInterval, meshtNodes, meshtText;
    char   meshtCom[8];
    char   missions[400];            /* Data Sync missions we follow, separated by | */
} CONFIG;

typedef struct {
    char   uid[96], type[40], cs[48], team[20], role[24], endpoint[48], remarks[128];
    double lat, lon, course, speed;
    int    hastrack;
    DWORD  seen, stale, expire;
    char   via;               /* 'M' mesh, 'S' server, 'I' imported, 'O' own marker */
    int    own;               /* dropped by us */
    char   iconPath[160];     /* iconset icon, if any */
    unsigned long color;      /* ARGB spot-map color */
    int    hasColor;
    unsigned fenceIn, fenceKnown;   /* geofence state bits */
    int    fenceGen;
    double *trail;            /* lat,lon pairs ring */
    int    tn, tpos;
    char   video[256];        /* video feed URL (<__video>) */
    char   photo[MAX_PATH];   /* photo attached in a data package */
} CONTACT;

typedef struct {
    char   uid[96], from[48], kind[48];
    double lat, lon;
    DWORD  since;
} ALERT;

typedef struct {
    OVITEM it;
} OVERLAY;

/* ---- globals (main.c) ---- */
extern CONFIG cfg;
extern char exeDir[MAX_PATH], iniPath[MAX_PATH];
extern HINSTANCE hInst;
extern HWND hMain, hMap, hList, hChatList, hChatEdit, hChatTo, hSend, hStatus;
extern CONTACT con[MAXC];
extern int ncon;
extern char selUid[96];
extern ALERT alerts[16];
extern int nalerts;
extern OVERLAY *ovs;
extern int novs;
extern double *selfTrail;
extern int selfTn, selfTpos;
extern int emergencyOn;
extern char emergencyKind[32];

/* main.c */
void   my_pos(double *lat, double *lon, const char **how);
int    gps_fresh(void);
int    gps_heading(double *hdg, double *spd);   /* spd m/s; returns 1 if moving */
int    contact_find(const char *uid);
void   contact_select(const char *uid);
void   ui_refresh_soon(void);
void   send_cot(const char *xml, int n);          /* mesh SA + server */
void   drop_marker(double lat, double lon, const char *type, const char *name);
void   delete_own_marker(const char *uid);
void   start_measure(double lat, double lon);
void   chat_add(const char *who, const char *room, const char *text);
COLORREF team_color(const char *t);

/* map.c */
extern int mapZoom;
extern double mapCx, mapCy;                       /* world pixels at mapZoom */
extern int measureState;                          /* 0 off, 1 waiting A, 2 waiting B, 3 shown */
extern double measA[2], measB[2];
void   map_register(HINSTANCE hi);
void   map_set_center(double lat, double lon);
void   map_get_center(double *lat, double *lon);
void   map_zoom_by(int dz);
void   map_invalidate(void);
void   map_load_image(void);
void   map_follow_update(void);

/* tiles.c */
void   tiles_start(void);
void   tiles_stop(void);
void   tiles_config_changed(void);
HBITMAP tile_get(int layer, int z, int x, int y, int request);
const unsigned long *tile_get_px(int layer, int z, int x, int y, int request);
#define LAYER_HYDRO 4
void   tiles_on_ready(LPARAM lp);
void   tiles_status(char *out);
int    bulk_start(int layer, double n, double s, double w, double e, int z0, int z1);
int    bulk_start_list(int layer, int *list, long n);   /* z,x,y triples, malloc'd */
void   bulk_cancel(void);
long   bulk_count(double n, double s, double w, double e, int z0, int z1);
const char *layer_name(int layer);
long   bulk_done(void);
long   bulk_total(void);
long   bulk_failed(void);
int    bulk_running(void);
int    map_image_loaded(void);
long   stream_generation(void);

/* net98.c */
extern int meshOk, streamState;
extern char streamErr[160];
extern char myIp[20];
void   net_start(void);
void   net_stop(void);
void   mesh_start(void);
void   mesh_stop(void);
void   mesh_send_sa(const char *d, int n);
void   mesh_send_chat(const char *d, int n);
void   mesh_read(SOCKET s);
void   stream_start(void);
void   stream_stop(void);
void   stream_send(const char *d, int n);
void   stream_on_data(int len, char *buf);
void   dm_listen_start(void);
void   dm_on_accept(void);
void   dm_on_sock(SOCKET s, LPARAM lp);
void   dm_send(const char *endpoint, const char *xml, int n);
void   cot_log(const char *dir, const char *xml, int n);
void   handle_event(EVT *e, char via, const char *raw, int rawLen);

/* icons.c */
typedef struct { int w, h; unsigned long *px; } TAKICON;   /* premultiplied ARGB */
void   icons_load_all(void);
int    iconset_import(const unsigned char *d, int n, char *msg);
const TAKICON *icon_get(const char *path);
int    icon_pick(HWND owner, char *path, int n);
int    iconset_count(void);

/* pkgs.c */
void   pkgs_offer(const EVT *e);
void   pkgs_on_offer(void);
void   pkgs_on_fetch(LPARAM lp);
void   pkgs_dialog(HWND owner);
void   channels_dialog(HWND owner);
void   channels_on_done(LPARAM lp);
void   channels_refresh(void);
void   channels_status(char *out);
int    enroll_dialog(HWND owner);
void   ui_status_refresh(void);
void   alert_sound(int kind);
int    alerts_dialog(HWND owner);
int    browse(HWND owner, const char *filter, char *file, int n);
int    contact_is_user(const CONTACT *c);
void   status_note(const char *s);
void   cfg_save(void);
void   update_buttons_soon(void);
void   map_view_bounds(double *s, double *w, double *n, double *e);
/* route98.c */
#include "route.h"
typedef struct { int next, leg; double toNext, off, left, legDist, legBrg; } RTSTATE;
extern ROUTE rtAct;
extern int routeOn;
extern RTSTATE rtState;
void   route_to(double lat, double lon, const char *name);
void   route_on_done(LPARAM lp);
void   route_follow_points(const double *pts, int n, const char *name);
void   route_stop(void);
void   route_tick(void);
void   route_list_dialog(HWND owner);
void   route_settings_dialog(HWND owner);
void   roads_dialog(HWND owner);

/* xpfeat.c - video, photos, tablet */
void   video_note(const char *url, const char *name, const char *uid);
void   video_watch(HWND owner, const char *url, const char *name);
void   videos_dialog(HWND owner);
void   photos_load(void);
int    photo_for_uid(const char *uid, char *out, int n);
int    photos_from_zip(const unsigned char *d, int len, const char *path);
int    photos_add_file(const char *path);
void   photos_dialog(HWND owner, const char *path);
void   tablet_keyboard(HWND owner);
int    quick_dialog(HWND owner);
int    quick_get(int n, char *out, int len);
/* missions.c - Data Sync */
void   missions_dialog(HWND owner);
void   missions_on_done(LPARAM lp);
void   missions_on_change(const char *name);
void   missions_tick(int serverUp);
/* meshtastic.c */
extern int meshtOk;
void   mesht_start(void);
void   mesht_stop(void);
void   mesht_poll(void);
void   mesht_send_pli(void);
void   mesht_send_chat(const char *text, const char *toUid, const char *toCs);
void   mesht_status(char *out);

/* main.c */
int    import_any(const char *path, int remember, char *msg);

/* shapes.c - drawings (ATAK u-d-f / u-d-r / u-d-c-c / b-m-r / u-rb-a) */
#define MAXSH 300
#define SH_LINE   0
#define SH_POLY   1
#define SH_CIRCLE 2
typedef struct {
    char   uid[96], type[24], name[64];
    int    kind, npts, width, hasFill, own, fence;
    double *pts;              /* lat,lon pairs */
    double clat, clon, radius;  /* circle: meters */
    COLORREF stroke, fill;
    DWORD  stale;
    char   via;
} SHAPE;
extern SHAPE shapes[MAXSH];
extern int nshapes;
int    shape_put(const EVT *e, char via);
void   shape_remove_uid(const char *uid);
int    shape_find(const char *uid);
void   shapes_expire(void);
void   shapes_finish(int kind, const double *pts, int n);    /* from draw mode */
void   shapes_resend(void);
void   shapes_load(void);
void   shapes_save(void);
void   shape_delete_own(const char *uid);
void   shape_toggle_fence(const char *uid);
int    fence_generation(void);
void   fences_check(const char *who, const char *uid, double lat, double lon, unsigned *in, unsigned *known);
int    build_shape(char *out, int max, const SHAPE *sh);
int    build_marker_pub(char *out, const CONTACT *m);

/* map.c drawing/navigation */
extern int drawMode;                    /* 0 off, 1 line, 2 polygon, 3 rectangle, 4 circle */
extern int navOn;
extern double navLat, navLon;
extern char navName[48], navUid[96];
void   map_start_draw(int mode);
void   map_finish_draw(void);
void   map_cancel_draw(void);
void   nav_set(double lat, double lon, const char *name, const char *uid);
void   nav_clear(void);

/* diag.c */
void   diag(const char *fmt, ...);
void   diag_start(void);
void   diag_memory(void);

/* radio98.c */
extern int radioOk;
void   radio_start(void);
void   radio_stop(void);
void   radio_poll(void);
void   radio_send_text(const char *info);
void   radio_send_sa(void);
void   radio_send_chat(const char *msgid, const char *toUid, const char *text);
void   radio_send_marker(const CONTACT *m);
void   radio_send_alert(const char *uid, const char *callsign, const char *type, double lat, double lon);
void   radio_send_delete(const char *uid);
void   radio_status(char *out);

/* net98.c additions */
void   httpd_start(void);
void   httpd_stop(void);
void   httpd_on_accept(void);
void   httpd_register(const char *sha, const char *path);
void   gateway_forward(const EVT *e, char via, const char *raw, int rawLen);

/* pkgs.c additions */
void   pkgs_send_dialog(HWND owner);

/* main.c additions */
void   iso_now(char *out, long addSecs);
void   goto_dialog(HWND owner);

void status_set(int part, const char *s);
#endif
