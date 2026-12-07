/* TAK XP - anti-aliased map drawing through the GDI+ flat API (gdiplus.dll ships with XP).
 * Draws straight into the map's 32-bit DIB sections, so GDI text and GDI+ shapes share one buffer. */
#include "takxp.h"
#include "aa.h"

typedef struct { UINT32 ver; void *dbg; BOOL noThread, noCodecs; } GPSTART;
typedef void GPG, GPI, GPP, GPB;
#define GP_RGB32      0x00022009
#define GP_SMOOTH_AA  4
#define GP_UNIT_WORLD 0

typedef int (WINAPI *T_Startup)(ULONG_PTR *, const GPSTART *, void *);
typedef void (WINAPI *T_Shutdown)(ULONG_PTR);
typedef int (WINAPI *T_BmpScan0)(int, int, int, int, BYTE *, GPI **);
typedef int (WINAPI *T_ImgGfx)(GPI *, GPG **);
typedef int (WINAPI *T_DelG)(GPG *);
typedef int (WINAPI *T_DispI)(GPI *);
typedef int (WINAPI *T_SetI)(GPG *, int);
typedef int (WINAPI *T_Pen)(DWORD, float, int, GPP **);
typedef int (WINAPI *T_PenI)(GPP *, int);
typedef int (WINAPI *T_DelP)(GPP *);
typedef int (WINAPI *T_Fill)(DWORD, GPB **);
typedef int (WINAPI *T_DelB)(GPB *);
typedef int (WINAPI *T_Line)(GPG *, GPP *, int, int, int, int);
typedef int (WINAPI *T_Lines)(GPG *, GPP *, const POINT *, int);
typedef int (WINAPI *T_FillPoly)(GPG *, GPB *, const POINT *, int, int);
typedef int (WINAPI *T_Ell)(GPG *, GPP *, int, int, int, int);
typedef int (WINAPI *T_FillEll)(GPG *, GPB *, int, int, int, int);

static HMODULE hGp;
static ULONG_PTR gpTok;
static T_Startup pStartup; static T_Shutdown pShutdown;
static T_BmpScan0 pBmp; static T_ImgGfx pGfx; static T_DelG pDelG; static T_DispI pDispI;
static T_SetI pSmooth, pFlush, pDash, pJoin, pStartCap, pEndCap;
static T_Pen pPen; static T_DelP pDelP; static T_Fill pFill; static T_DelB pDelB;
static T_Line pLine; static T_Lines pLines, pDrawPoly; static T_FillPoly pFillPoly;
static T_Ell pEll; static T_FillEll pFillEll;
static int gpOk;

#define LOAD(v, t, n) if (!(v = (t)GetProcAddress(hGp, n))) return 0
static int load_all(void)
{
    LOAD(pStartup, T_Startup, "GdiplusStartup");      LOAD(pShutdown, T_Shutdown, "GdiplusShutdown");
    LOAD(pBmp, T_BmpScan0, "GdipCreateBitmapFromScan0"); LOAD(pGfx, T_ImgGfx, "GdipGetImageGraphicsContext");
    LOAD(pDelG, T_DelG, "GdipDeleteGraphics");        LOAD(pDispI, T_DispI, "GdipDisposeImage");
    LOAD(pSmooth, T_SetI, "GdipSetSmoothingMode");    LOAD(pFlush, T_SetI, "GdipFlush");
    LOAD(pPen, T_Pen, "GdipCreatePen1");              LOAD(pDelP, T_DelP, "GdipDeletePen");
    LOAD(pDash, T_SetI, "GdipSetPenDashStyle");       LOAD(pJoin, T_SetI, "GdipSetPenLineJoin");
    LOAD(pStartCap, T_SetI, "GdipSetPenStartCap");    LOAD(pEndCap, T_SetI, "GdipSetPenEndCap");
    LOAD(pFill, T_Fill, "GdipCreateSolidFill");       LOAD(pDelB, T_DelB, "GdipDeleteBrush");
    LOAD(pLine, T_Line, "GdipDrawLineI");             LOAD(pLines, T_Lines, "GdipDrawLinesI");
    LOAD(pDrawPoly, T_Lines, "GdipDrawPolygonI");     LOAD(pFillPoly, T_FillPoly, "GdipFillPolygonI");
    LOAD(pEll, T_Ell, "GdipDrawEllipseI");            LOAD(pFillEll, T_FillEll, "GdipFillEllipseI");
    return 1;
}

int aa_start(void)
{
    GPSTART in;
    if (gpOk) return 1;
    hGp = LoadLibraryA("gdiplus.dll");
    if (!hGp) { diag("smooth lines: gdiplus.dll not found, using plain GDI"); return 0; }
    if (!load_all()) { FreeLibrary(hGp); hGp = NULL; diag("smooth lines: gdiplus.dll too old"); return 0; }
    memset(&in, 0, sizeof in);
    in.ver = 1;
    if (pStartup(&gpTok, &in, NULL) != 0) { FreeLibrary(hGp); hGp = NULL; diag("smooth lines: GDI+ did not start"); return 0; }
    gpOk = 1;
    diag("smooth lines: GDI+ ready");
    return 1;
}

int aa_available(void) { return gpOk; }

/* one GDI+ graphics per map buffer, rebuilt when the DC's bitmap changes */
typedef struct { HDC dc; void *bits; int w, h; GPI *img; GPG *g; } SURF;
static SURF surf[3];

static void surf_free(SURF *s)
{
    if (s->g) pDelG(s->g);
    if (s->img) pDispI(s->img);
    memset(s, 0, sizeof *s);
}

void aa_release(HDC dc)
{
    int i;
    for (i = 0; i < 3; i++) if (surf[i].dc == dc) surf_free(&surf[i]);
}

void aa_stop(void)
{
    int i;
    if (!gpOk) return;
    for (i = 0; i < 3; i++) surf_free(&surf[i]);
    pShutdown(gpTok);
    FreeLibrary(hGp);
    hGp = NULL;
    gpOk = 0;
}

static GPG *gfx_for(HDC dc)
{
    DIBSECTION ds;
    HGDIOBJ bmp;
    int i, free_ = -1;
    if (!gpOk || !cfg.smooth) return NULL;
    if (GetROP2(dc) != R2_COPYPEN || GetMapMode(dc) != MM_TEXT) return NULL;
    bmp = GetCurrentObject(dc, OBJ_BITMAP);
    if (!bmp || GetObjectA(bmp, sizeof ds, &ds) != sizeof ds) return NULL;
    if (ds.dsBm.bmBitsPixel != 32 || !ds.dsBm.bmBits || ds.dsBmih.biHeight > 0) return NULL;   /* top-down 32-bit only */
    for (i = 0; i < 3; i++) {
        if (surf[i].dc == dc) {
            if (surf[i].bits == ds.dsBm.bmBits && surf[i].w == ds.dsBm.bmWidth && surf[i].h == ds.dsBm.bmHeight) return surf[i].g;
            surf_free(&surf[i]);
            free_ = i;
            break;
        }
        if (!surf[i].dc && free_ < 0) free_ = i;
    }
    if (free_ < 0) { surf_free(&surf[0]); free_ = 0; }
    {
        SURF *s = &surf[free_];
        if (pBmp(ds.dsBm.bmWidth, ds.dsBm.bmHeight, ds.dsBm.bmWidthBytes, GP_RGB32, (BYTE *)ds.dsBm.bmBits, &s->img) != 0) { s->img = NULL; return NULL; }
        if (pGfx(s->img, &s->g) != 0) { pDispI(s->img); s->img = NULL; s->g = NULL; return NULL; }
        pSmooth(s->g, GP_SMOOTH_AA);
        s->dc = dc; s->bits = ds.dsBm.bmBits; s->w = ds.dsBm.bmWidth; s->h = ds.dsBm.bmHeight;
        return s->g;
    }
}

static DWORD argb(COLORREF c) { return 0xFF000000UL | ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c); }

/* a GDI+ pen matching the DC's pen; NULL for PS_NULL (or an unusual pen we leave to GDI: *gdi = 1) */
static GPP *pen_for(HDC dc, int *gdi)
{
    LOGPEN lp;
    GPP *p = NULL;
    HGDIOBJ h = GetCurrentObject(dc, OBJ_PEN);
    int st;
    *gdi = 0;
    if (GetObjectA(h, sizeof lp, &lp) != sizeof lp) { *gdi = 1; return NULL; }
    st = lp.lopnStyle & PS_STYLE_MASK;
    if (st == PS_NULL) return NULL;
    if (st != PS_SOLID && st != PS_DASH && st != PS_DOT && st != PS_INSIDEFRAME) { *gdi = 1; return NULL; }
    if (pPen(argb(lp.lopnColor), (float)(lp.lopnWidth.x > 0 ? lp.lopnWidth.x : 1), GP_UNIT_WORLD, &p) != 0) { *gdi = 1; return NULL; }
    if (st == PS_DASH) pDash(p, 1);
    else if (st == PS_DOT) pDash(p, 2);
    else { pJoin(p, 2); pStartCap(p, 2); pEndCap(p, 2); }      /* round, like GDI's geometric pens */
    return p;
}

/* a GDI+ brush for the DC's brush; NULL for hollow (or patterned: *gdi = 1) */
static GPB *brush_for(HDC dc, int *gdi)
{
    LOGBRUSH lb;
    GPB *b = NULL;
    HGDIOBJ h = GetCurrentObject(dc, OBJ_BRUSH);
    *gdi = 0;
    if (GetObjectA(h, sizeof lb, &lb) != sizeof lb) { *gdi = 1; return NULL; }
    if (lb.lbStyle == BS_NULL) return NULL;
    if (lb.lbStyle != BS_SOLID) { *gdi = 1; return NULL; }
    if (pFill(argb(lb.lbColor), &b) != 0) { *gdi = 1; return NULL; }
    return b;
}

BOOL aa_MoveToEx(HDC dc, int x, int y, LPPOINT old) { return MoveToEx(dc, x, y, old); }

BOOL aa_LineTo(HDC dc, int x, int y)
{
    GPG *g = gfx_for(dc);
    GPP *p;
    POINT cur;
    int gdi;
    if (!g) return LineTo(dc, x, y);
    p = pen_for(dc, &gdi);
    if (gdi) return LineTo(dc, x, y);
    GetCurrentPositionEx(dc, &cur);
    if (p) {
        GdiFlush();
        pLine(g, p, cur.x, cur.y, x, y);
        pFlush(g, 1);
        pDelP(p);
    }
    return MoveToEx(dc, x, y, NULL);
}

BOOL aa_Polyline(HDC dc, const POINT *pt, int n)
{
    GPG *g = gfx_for(dc);
    GPP *p;
    int gdi;
    if (!g || n < 2) return Polyline(dc, pt, n);
    p = pen_for(dc, &gdi);
    if (gdi) return Polyline(dc, pt, n);
    if (p) { GdiFlush(); pLines(g, p, pt, n); pFlush(g, 1); pDelP(p); }
    return TRUE;
}

BOOL aa_Polygon(HDC dc, const POINT *pt, int n)
{
    GPG *g = gfx_for(dc);
    GPP *p;
    GPB *b;
    int gp, gb;
    if (!g || n < 3) return Polygon(dc, pt, n);
    p = pen_for(dc, &gp);
    b = brush_for(dc, &gb);
    if (gp || gb) { if (p) pDelP(p); if (b) pDelB(b); return Polygon(dc, pt, n); }
    GdiFlush();
    if (b) { pFillPoly(g, b, pt, n, GetPolyFillMode(dc) == WINDING ? 1 : 0); pDelB(b); }
    if (p) { pDrawPoly(g, p, pt, n); pDelP(p); }
    pFlush(g, 1);
    return TRUE;
}

BOOL aa_Ellipse(HDC dc, int l, int t, int r, int b_)
{
    GPG *g = gfx_for(dc);
    GPP *p;
    GPB *b;
    int gp, gb, w = r - l - 1, h = b_ - t - 1;
    if (!g || w < 2 || h < 2) return Ellipse(dc, l, t, r, b_);
    p = pen_for(dc, &gp);
    b = brush_for(dc, &gb);
    if (gp || gb) { if (p) pDelP(p); if (b) pDelB(b); return Ellipse(dc, l, t, r, b_); }
    GdiFlush();
    if (b) { pFillEll(g, b, l, t, w, h); pDelB(b); }
    if (p) { pEll(g, p, l, t, w, h); pDelP(p); }
    pFlush(g, 1);
    return TRUE;
}
