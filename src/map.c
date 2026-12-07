/* TAK98 - map view: Web Mercator tiles, track-up rotation, symbols, HUD, tools */
#include "takxp.h"
#define AA_WRAP
#include "aa.h"

int    mapZoom = 12;
double mapCx, mapCy;
int    measureState;
double measA[2], measB[2];
int    drawMode;
int    navOn;
double navLat, navLon;
char   navName[48], navUid[96];
static double drawPts[MAXSP * 2];
static int drawN;
static DWORD navArrivedBeep;

static HBITMAP hMapImg;
static int imgW, imgH;
static HDC baseDC, outDC, tileDC;
static HBITMAP baseBmp, outBmp, baseOld, outOld;
static unsigned long *basePx, *outPx;
static int baseW, baseH, outW, outH;
static double rotDeg;
static int rotOn;
static int curX = -1, curY = -1;
static int dragging, dragMoved, dragX, dragY, pressX, pressY;
static HFONT fBig, fMid, fSmall;
static int blink;

#define TMR_LONGPRESS 50
#define TMR_BLINK     51
#define MINZ 3
#define MAXZ 18
#define TILE_MAXZ 16             /* deepest level USGS serves */

/* ---------------- projection ---------------- */
static int W, H;

void map_get_center(double *lat, double *lon) { merc_latlon(mapCx, mapCy, mapZoom, lat, lon); }

void map_set_center(double lat, double lon)
{
    merc_world(lat, lon, mapZoom, &mapCx, &mapCy);
    map_invalidate();
}

void map_zoom_by(int dz)
{
    int nz = mapZoom + dz;
    double f;
    if (nz < MINZ) nz = MINZ;
    if (nz > MAXZ) nz = MAXZ;
    f = (double)(1L << nz) / (double)(1L << mapZoom);
    mapCx *= f; mapCy *= f;
    if (measureState) { /* points are lat/lon, nothing to rescale */ }
    mapZoom = nz;
    cfg.zoom = nz;
    map_invalidate();
}

void map_invalidate(void) { if (hMap) InvalidateRect(hMap, NULL, FALSE); }

static void w2s(double lat, double lon, double *sx, double *sy)
{
    double wx, wy, dx, dy;
    merc_world(lat, lon, mapZoom, &wx, &wy);
    dx = wx - mapCx; dy = wy - mapCy;
    if (rotOn) {
        double r = rotDeg * PI / 180.0, c = cos(r), s = sin(r);
        double rx = dx * c + dy * s, ry = -dx * s + dy * c;
        dx = rx; dy = ry;
    }
    *sx = W / 2.0 + dx;
    *sy = H / 2.0 + dy;
}

static void s2w(double sx, double sy, double *lat, double *lon)
{
    double qx = sx - W / 2.0, qy = sy - H / 2.0, px = qx, py = qy;
    if (rotOn) {
        double r = rotDeg * PI / 180.0, c = cos(r), s = sin(r);
        px = qx * c - qy * s;
        py = qx * s + qy * c;
    }
    merc_latlon(mapCx + px, mapCy + py, mapZoom, lat, lon);
}

/* base buffer coordinates (north-up, centered) */
static void w2b(double lat, double lon, double *bx, double *by)
{
    double wx, wy;
    merc_world(lat, lon, mapZoom, &wx, &wy);
    *bx = baseW / 2.0 + (wx - mapCx);
    *by = baseH / 2.0 + (wy - mapCy);
}

static double meters_per_px(void)
{
    double lat, lon;
    map_get_center(&lat, &lon);
    return 156543.03392 * cos(lat * PI / 180.0) / (double)(1L << mapZoom);
}

/* ---------------- buffers ---------------- */
static HBITMAP make_dib(HDC ref, int w, int h, unsigned long **px)
{
    BITMAPINFO bi;
    void *bits = NULL;
    HBITMAP b;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    b = CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    *px = (unsigned long *)bits;
    return b;
}

static int ensure_buffers(HDC ref, int bw, int bh, int ow, int oh)
{
    if (!baseDC) { baseDC = CreateCompatibleDC(ref); outDC = CreateCompatibleDC(ref); tileDC = CreateCompatibleDC(ref); }
    if (bw != baseW || bh != baseH || !baseBmp) {
        if (baseBmp) { aa_release(baseDC); SelectObject(baseDC, baseOld); DeleteObject(baseBmp); }
        baseBmp = make_dib(ref, bw, bh, &basePx);
        if (!baseBmp) { baseW = baseH = 0; return 0; }
        baseOld = (HBITMAP)SelectObject(baseDC, baseBmp);
        baseW = bw; baseH = bh;
    }
    if (ow != outW || oh != outH || !outBmp) {
        if (outBmp) { aa_release(outDC); SelectObject(outDC, outOld); DeleteObject(outBmp); }
        outBmp = make_dib(ref, ow, oh, &outPx);
        if (!outBmp) { outW = outH = 0; return 0; }
        outOld = (HBITMAP)SelectObject(outDC, outBmp);
        outW = ow; outH = oh;
    }
    return 1;
}

/* nearest-neighbour rotation of the base buffer into the output buffer */
static void rotate_base(void)
{
    double r = rotDeg * PI / 180.0;
    long c = (long)(cos(r) * 65536.0), s = (long)(sin(r) * 65536.0);
    long bcx = (long)baseW << 15, bcy = (long)baseH << 15;     /* center * 65536 / 2 */
    int u, v;
    unsigned long bg = cfg.night ? 0x000000 : 0xDEEAEC;
    GdiFlush();
    for (v = 0; v < outH; v++) {
        long qy = v - outH / 2, qx0 = -outW / 2;
        long px = qx0 * c - qy * s + bcx;      /* base x * 65536 */
        long py = qx0 * s + qy * c + bcy;
        unsigned long *o = outPx + (long)v * outW;
        for (u = 0; u < outW; u++) {
            long ix = px >> 16, iy = py >> 16;
            o[u] = ((unsigned long)ix < (unsigned long)baseW && (unsigned long)iy < (unsigned long)baseH)
                   ? basePx[iy * baseW + ix] : bg;
            px += c; py += s;
        }
    }
}

/* ---------------- line clipping (keeps Win9x 16-bit GDI coords safe) ---------------- */
static int clip_seg(double *x0, double *y0, double *x1, double *y1, double xmin, double ymin, double xmax, double ymax)
{
    double t0 = 0, t1 = 1, dx = *x1 - *x0, dy = *y1 - *y0;
    double p[4], q[4];
    int i;
    p[0] = -dx; q[0] = *x0 - xmin;
    p[1] = dx;  q[1] = xmax - *x0;
    p[2] = -dy; q[2] = *y0 - ymin;
    p[3] = dy;  q[3] = ymax - *y0;
    for (i = 0; i < 4; i++) {
        if (p[i] == 0) { if (q[i] < 0) return 0; }
        else {
            double t = q[i] / p[i];
            if (p[i] < 0) { if (t > t1) return 0; if (t > t0) t0 = t; }
            else { if (t < t0) return 0; if (t < t1) t1 = t; }
        }
    }
    *x1 = *x0 + t1 * dx; *y1 = *y0 + t1 * dy;
    *x0 = *x0 + t0 * dx; *y0 = *y0 + t0 * dy;
    return 1;
}

static void seg(HDC dc, double x0, double y0, double x1, double y1, int w, int h)
{
    if (!clip_seg(&x0, &y0, &x1, &y1, -50, -50, w + 50, h + 50)) return;
    MoveToEx(dc, (int)x0, (int)y0, NULL);
    LineTo(dc, (int)x1, (int)y1);
}

/* ---------------- base layer ---------------- */
static void draw_tiles(HDC dc)
{
    int z = mapZoom, n = 1 << z, tx0, ty0, tx1, ty1, tx, ty, drawn = 0;
    double ox = mapCx - baseW / 2.0, oy = mapCy - baseH / 2.0;
    if (cfg.layer == 2) return;
    tx0 = (int)floor(ox / 256); ty0 = (int)floor(oy / 256);
    tx1 = (int)floor((ox + baseW) / 256); ty1 = (int)floor((oy + baseH) / 256);
    SetStretchBltMode(dc, COLORONCOLOR);
    for (ty = ty0; ty <= ty1; ty++) {
        if (ty < 0 || ty >= n) continue;
        for (tx = tx0; tx <= tx1; tx++) {
            int wx = ((tx % n) + n) % n, k, k0 = z > TILE_MAXZ ? z - TILE_MAXZ : 0;
            int dx = (int)floor(tx * 256 - ox), dy = (int)floor(ty * 256 - oy);
            HBITMAP b = k0 ? NULL : tile_get(cfg.layer, z, wx, ty, 1);
            if (b) {
                HBITMAP o = (HBITMAP)SelectObject(tileDC, b);
                BitBlt(dc, dx, dy, 256, 256, tileDC, 0, 0, SRCCOPY);
                SelectObject(tileDC, o);
                drawn++;
                continue;
            }
            /* above the deepest USGS level, or while loading: stretch a parent tile */
            for (k = k0 ? k0 : 1; k <= k0 + 5 && z - k >= 0; k++) {
                int px = wx >> k, py = ty >> k, sub = 256 >> k;
                HBITMAP pb = tile_get(cfg.layer, z - k, px, py, k == k0);
                if (pb) {
                    HBITMAP o = (HBITMAP)SelectObject(tileDC, pb);
                    if (sub < 1) sub = 1;
                    StretchBlt(dc, dx, dy, 256, 256, tileDC, (wx - (px << k)) * sub, (ty - (py << k)) * sub,
                               sub, sub, SRCCOPY);
                    SelectObject(tileDC, o);
                    break;
                }
            }
        }
    }
    (void)drawn;
}

/* blend a premultiplied 32-bit overlay tile (or a stretched part of a parent) into the base buffer */
static void blend_tile(const unsigned long *src, int sx, int sy, int sub, int dx, int dy)
{
    int x, y;
    for (y = 0; y < 256; y++) {
        int by = dy + y;
        const unsigned long *row;
        if (by < 0 || by >= baseH) continue;
        row = src + (sy + y * sub / 256) * 256;
        for (x = 0; x < 256; x++) {
            int bx = dx + x;
            unsigned long p, a, d;
            if (bx < 0 || bx >= baseW) continue;
            p = row[sx + x * sub / 256];
            a = p >> 24;
            if (!a) continue;
            d = basePx[by * baseW + bx];
            basePx[by * baseW + bx] =
                ((((p >> 16) & 0xFF) + (((d >> 16) & 0xFF) * (255 - a)) / 255) << 16) |
                ((((p >> 8) & 0xFF) + (((d >> 8) & 0xFF) * (255 - a)) / 255) << 8) |
                ((p & 0xFF) + ((d & 0xFF) * (255 - a)) / 255);
        }
    }
}

static void draw_hydro(void)
{
    int z = mapZoom, n = 1 << z, tx0, ty0, tx1, ty1, tx, ty;
    double ox = mapCx - baseW / 2.0, oy = mapCy - baseH / 2.0;
    if (!cfg.hydro) return;
    GdiFlush();
    tx0 = (int)floor(ox / 256); ty0 = (int)floor(oy / 256);
    tx1 = (int)floor((ox + baseW) / 256); ty1 = (int)floor((oy + baseH) / 256);
    for (ty = ty0; ty <= ty1; ty++) {
        if (ty < 0 || ty >= n) continue;
        for (tx = tx0; tx <= tx1; tx++) {
            int wx = ((tx % n) + n) % n, k, k0 = z > TILE_MAXZ ? z - TILE_MAXZ : 0;
            int dx = (int)floor(tx * 256 - ox), dy = (int)floor(ty * 256 - oy);
            const unsigned long *px = k0 ? NULL : tile_get_px(LAYER_HYDRO, z, wx, ty, 1);
            if (px) { blend_tile(px, 0, 0, 256, dx, dy); continue; }
            for (k = k0 ? k0 : 1; k <= k0 + 4 && z - k >= 0; k++) {
                int pxx = wx >> k, py = ty >> k, sub = 256 >> k;
                const unsigned long *pp = tile_get_px(LAYER_HYDRO, z - k, pxx, py, k == k0);
                if (pp && sub >= 1) { blend_tile(pp, (wx - (pxx << k)) * sub, (ty - (py << k)) * sub, sub, dx, dy); break; }
            }
        }
    }
}

static void draw_grid(HDC dc)
{
    static const double steps[] = { 10, 5, 2, 1, 0.5, 0.2, 0.1, 0.05, 0.02, 0.01, 0.005, 0.002, 0.001 };
    double step = 30, latT, latB, lonL, lonR, v, x, y, ppd;
    int i, dec, guard;
    char lab[32];
    HPEN pen, op;
    merc_latlon(mapCx - baseW / 2.0, mapCy - baseH / 2.0, mapZoom, &latT, &lonL);
    merc_latlon(mapCx + baseW / 2.0, mapCy + baseH / 2.0, mapZoom, &latB, &lonR);
    ppd = 256.0 * (double)(1L << mapZoom) / 360.0;
    for (i = 0; i < (int)(sizeof steps / sizeof steps[0]); i++) if (steps[i] * ppd >= 90) step = steps[i];
    dec = step >= 1 ? 0 : step >= 0.1 ? 1 : step >= 0.01 ? 2 : 3;
    pen = CreatePen(PS_SOLID, 1, cfg.night ? RGB(90, 20, 20) : RGB(170, 170, 160));
    op = (HPEN)SelectObject(dc, pen);
    SetTextColor(dc, cfg.night ? RGB(150, 40, 40) : RGB(90, 90, 90));
    SetBkMode(dc, TRANSPARENT);
    guard = 0;
    for (v = floor(latB / step) * step; v <= latT && guard < 200; v += step, guard++) {
        w2b(v, lonL, &x, &y);
        MoveToEx(dc, 0, (int)y, NULL); LineTo(dc, baseW, (int)y);
        sprintf(lab, "%.*f", dec, v); TextOutA(dc, 4, (int)y - 14, lab, (int)strlen(lab));
    }
    guard = 0;
    for (v = floor(lonL / step) * step; v <= lonR && guard < 200; v += step, guard++) {
        w2b(latT, v, &x, &y);
        MoveToEx(dc, (int)x, 0, NULL); LineTo(dc, (int)x, baseH);
        sprintf(lab, "%.*f", dec, v); TextOutA(dc, (int)x + 2, 4, lab, (int)strlen(lab));
    }
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void draw_image(HDC dc)
{
    double x0, y0, x1, y1;
    HBITMAP o;
    if (!hMapImg || cfg.mapN <= cfg.mapS || cfg.mapE <= cfg.mapW) return;
    w2b(cfg.mapN, cfg.mapW, &x0, &y0);
    w2b(cfg.mapS, cfg.mapE, &x1, &y1);
    if (x1 < 0 || y1 < 0 || x0 > baseW || y0 > baseH) return;
    o = (HBITMAP)SelectObject(tileDC, hMapImg);
    SetStretchBltMode(dc, COLORONCOLOR);
    if (x0 > -16000 && y0 > -16000 && x1 < 16000 && y1 < 16000) {
        StretchBlt(dc, (int)x0, (int)y0, (int)(x1 - x0), (int)(y1 - y0), tileDC, 0, 0, imgW, imgH, SRCCOPY);
    } else {                                               /* zoomed far in: blit the visible part */
        double fx = imgW / (x1 - x0), fy = imgH / (y1 - y0);
        double cx0 = x0 < 0 ? 0 : x0, cy0 = y0 < 0 ? 0 : y0;
        double cx1 = x1 > baseW ? baseW : x1, cy1 = y1 > baseH ? baseH : y1;
        int sx = (int)((cx0 - x0) * fx), sy = (int)((cy0 - y0) * fy);
        int sw = (int)((cx1 - cx0) * fx) + 1, sh = (int)((cy1 - cy0) * fy) + 1;
        if (sw > 0 && sh > 0)
            StretchBlt(dc, (int)cx0, (int)cy0, (int)(cx1 - cx0), (int)(cy1 - cy0), tileDC, sx, sy, sw, sh, SRCCOPY);
    }
    SelectObject(tileDC, o);
}

static void draw_lines_overlays(HDC dc)
{
    int i, k;
    for (i = 0; i < novs; i++) {
        OVITEM *it = &ovs[i].it;
        COLORREF col;
        HPEN pen, op;
        double px = 0, py = 0;
        if (it->kind == OV_POINT || it->npts < 2) continue;
        col = it->color == 0xFFFFFFFFUL ? RGB(200, 0, 200) : (COLORREF)it->color;
        if (cfg.night) col = RGB(GetRValue(col) / 2 + 40, GetGValue(col) / 4, GetBValue(col) / 4);
        pen = CreatePen(PS_SOLID, 3, col);
        op = (HPEN)SelectObject(dc, pen);
        for (k = 0; k < it->npts; k++) {
            double x, y;
            w2b(it->pts[k * 2], it->pts[k * 2 + 1], &x, &y);
            if (k) seg(dc, px, py, x, y, baseW, baseH);
            px = x; py = y;
        }
        if (it->kind == OV_POLY && it->npts > 2) {
            double x, y;
            w2b(it->pts[0], it->pts[1], &x, &y);
            seg(dc, px, py, x, y, baseW, baseH);
        }
        SelectObject(dc, op);
        DeleteObject(pen);
    }
}

static void shape_outline(HDC dc, const SHAPE *sh, double *xs, double *ys, int *n)
{
    int k, m = 0;
    if (sh->kind == SH_CIRCLE) {
        for (k = 0; k < 72; k++) {
            double la, lo;
            dest_point(sh->clat, sh->clon, k * 5.0, sh->radius / 1000.0, &la, &lo);
            w2b(la, lo, &xs[m], &ys[m]); m++;
        }
    } else for (k = 0; k < sh->npts && m < MAXSP; k++) { w2b(sh->pts[k * 2], sh->pts[k * 2 + 1], &xs[m], &ys[m]); m++; }
    (void)dc;
    *n = m;
}

static void draw_shapes(HDC dc)
{
    static double xs[MAXSP + 80], ys[MAXSP + 80];
    int i, k, n;
    DWORD now = GetTickCount();
    for (i = 0; i < nshapes; i++) {
        SHAPE *sh = &shapes[i];
        int closed = sh->kind != SH_LINE, stale = !sh->own && (long)(now - sh->stale) > 0;
        COLORREF col = stale ? RGB(150, 150, 150) : sh->stroke;
        HPEN halo, pen, op;
        shape_outline(dc, sh, xs, ys, &n);
        if (n < 2) continue;
        if (cfg.night) col = RGB(GetRValue(col) / 2 + 60, GetGValue(col) / 5, GetBValue(col) / 5);
        if (sh->hasFill && closed && !stale) {
            int ok = 1;
            POINT pts[MAXSP + 80];
            for (k = 0; k < n; k++) {
                if (xs[k] < -15000 || xs[k] > 15000 || ys[k] < -15000 || ys[k] > 15000) { ok = 0; break; }
                pts[k].x = (int)xs[k]; pts[k].y = (int)ys[k];
            }
            if (ok) {
                HBRUSH hb = CreateHatchBrush(HS_BDIAGONAL, cfg.night ? col : sh->fill), ob = (HBRUSH)SelectObject(dc, hb);
                HPEN np = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
                SetBkMode(dc, TRANSPARENT);
                Polygon(dc, pts, n);
                SelectObject(dc, np); SelectObject(dc, ob); DeleteObject(hb);
            }
        }
        halo = CreatePen(PS_SOLID, sh->width + 2, cfg.night ? RGB(0, 0, 0) : (GetRValue(col) + GetGValue(col) + GetBValue(col) > 450 ? RGB(60, 60, 60) : RGB(255, 255, 255)));
        pen = CreatePen(sh->fence ? PS_SOLID : PS_SOLID, sh->width, col);
        op = (HPEN)SelectObject(dc, halo);
        for (k = 1; k < n; k++) seg(dc, xs[k - 1], ys[k - 1], xs[k], ys[k], baseW, baseH);
        if (closed) seg(dc, xs[n - 1], ys[n - 1], xs[0], ys[0], baseW, baseH);
        SelectObject(dc, pen);
        for (k = 1; k < n; k++) seg(dc, xs[k - 1], ys[k - 1], xs[k], ys[k], baseW, baseH);
        if (closed) seg(dc, xs[n - 1], ys[n - 1], xs[0], ys[0], baseW, baseH);
        SelectObject(dc, op);
        DeleteObject(halo); DeleteObject(pen);
    }
}

static void draw_trail(HDC dc, const double *t, int n, int pos, int cap, COLORREF col, int width)
{
    int i;
    double px = 0, py = 0;
    HPEN pen, op;
    if (!t || n < 2) return;
    pen = CreatePen(PS_SOLID, width, col);
    op = (HPEN)SelectObject(dc, pen);
    for (i = 0; i < n; i++) {
        int k = (pos - n + i + cap) % cap;
        double x, y;
        w2b(t[k * 2], t[k * 2 + 1], &x, &y);
        if (i) seg(dc, px, py, x, y, baseW, baseH);
        px = x; py = y;
    }
    SelectObject(dc, op);
    DeleteObject(pen);
}

/* ---------------- symbols ---------------- */
static COLORREF dimc(COLORREF c)
{
    if (!cfg.night) return c;
    return RGB(GetRValue(c) * 45 / 100 + 20, GetGValue(c) * 25 / 100, GetBValue(c) * 25 / 100);
}

static void quatrefoil(POINT *pt, int *n, int x, int y, int r, int half)
{
    /* four lobes; half: 0 full, 1 upper half (air), 2 lower half (subsurface) */
    int k, i, m = 0;
    double lr = r * 0.55;
    static const double cx[4] = { 0, 1, 0, -1 }, cy[4] = { -1, 0, 1, 0 };
    for (k = 0; k < 4; k++) {
        double a0 = (k * 90 - 90 - 90) * PI / 180.0;            /* lobe arc spans 180 deg outward */
        for (i = 0; i <= 8; i++) {
            double a = a0 + i * PI / 8.0;
            double px = x + cx[k] * (r - lr) + cos(a) * lr, py = y + cy[k] * (r - lr) + sin(a) * lr;
            if (half == 1 && py > y) py = y;
            if (half == 2 && py < y) py = y;
            pt[m].x = (int)px; pt[m].y = (int)py; m++;
        }
    }
    *n = m;
}

static void draw_symbol(HDC dc, int x, int y, const char *type, const char *team, int stale, int big)
{
    char aff = (type[0] == 'a' && type[1] == '-') ? type[2] : '?';
    char dim = (type[0] == 'a' && type[1] == '-' && type[3] == '-') ? type[4] : 'G';
    const char *fn = (strlen(type) > 6) ? type + 6 : "";
    int r = big ? 12 : 9;
    COLORREF fill;
    int frame;                         /* 0 friend, 1 hostile, 2 neutral, 3 unknown */
    HBRUSH br, ob;
    HPEN pen, op;
    POINT pt[48];
    int n = 0;

    if (!strncmp(type, "a-f-G-U-C", 9) && team && team[0] && !type[9]) {     /* TAK user */
        br = CreateSolidBrush(stale ? RGB(150, 150, 150) : dimc(team_color(team)));
        ob = (HBRUSH)SelectObject(dc, br);
        op = (HPEN)SelectObject(dc, GetStockObject(cfg.night ? WHITE_PEN : BLACK_PEN));
        Ellipse(dc, x - r + 2, y - r + 2, x + r - 1, y + r - 1);
        SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(br);
        return;
    }
    if (type[0] == 'b' && !strncmp(type, "b-m-p", 5)) {                     /* waypoint / point */
        br = CreateSolidBrush(dimc(RGB(255, 140, 0)));
        ob = (HBRUSH)SelectObject(dc, br);
        op = (HPEN)SelectObject(dc, GetStockObject(BLACK_PEN));
        pt[0].x = x; pt[0].y = y; pt[1].x = x - 6; pt[1].y = y - 12; pt[2].x = x + 6; pt[2].y = y - 12;
        Polygon(dc, pt, 3);
        Ellipse(dc, x - 6, y - 18, x + 7, y - 6);
        SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(br);
        return;
    }
    switch (aff) {
    case 'f': case 'a': case 'd': case 'm': frame = 0; fill = RGB(128, 224, 255); break;
    case 'h': case 's': case 'j': case 'k': frame = 1; fill = RGB(255, 128, 128); break;
    case 'n': frame = 2; fill = RGB(170, 255, 170); break;
    case 'u': case 'p': case 'o': frame = 3; fill = RGB(255, 255, 128); break;
    default:
        br = CreateSolidBrush(dimc(RGB(200, 200, 200)));
        ob = (HBRUSH)SelectObject(dc, br);
        op = (HPEN)SelectObject(dc, GetStockObject(BLACK_PEN));
        Ellipse(dc, x - 4, y - 4, x + 5, y + 5);
        SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(br);
        return;
    }
    if (stale) fill = RGB(190, 190, 190);
    br = CreateSolidBrush(dimc(fill));
    pen = CreatePen(PS_SOLID, 2, cfg.night ? RGB(200, 60, 60) : RGB(0, 0, 0));
    ob = (HBRUSH)SelectObject(dc, br);
    op = (HPEN)SelectObject(dc, pen);
    if (dim == 'A' || dim == 'P') {                                       /* air / space: upper half */
        if (frame == 0) { Chord(dc, x - r - 2, y - r - 4, x + r + 3, y + r + 6, x + r + 3, y + 2, x - r - 2, y + 2); }
        else if (frame == 1) { pt[0].x = x - r; pt[0].y = y + 4; pt[1].x = x - r; pt[1].y = y - 2; pt[2].x = x; pt[2].y = y - r - 4;
                               pt[3].x = x + r; pt[3].y = y - 2; pt[4].x = x + r; pt[4].y = y + 4; Polygon(dc, pt, 5); }
        else if (frame == 2) Rectangle(dc, x - r, y - r, x + r + 1, y + 5);
        else { quatrefoil(pt, &n, x, y + 2, r + 2, 1); Polygon(dc, pt, n); }
    } else if (dim == 'U') {                                              /* subsurface: lower half */
        if (frame == 0) { Chord(dc, x - r - 2, y - r - 6, x + r + 3, y + r + 4, x - r - 2, y - 2, x + r + 3, y - 2); }
        else if (frame == 1) { pt[0].x = x - r; pt[0].y = y - 4; pt[1].x = x - r; pt[1].y = y + 2; pt[2].x = x; pt[2].y = y + r + 4;
                               pt[3].x = x + r; pt[3].y = y + 2; pt[4].x = x + r; pt[4].y = y - 4; Polygon(dc, pt, 5); }
        else if (frame == 2) Rectangle(dc, x - r, y - 5, x + r + 1, y + r + 1);
        else { quatrefoil(pt, &n, x, y - 2, r + 2, 2); Polygon(dc, pt, n); }
    } else {                                                              /* ground / sea surface */
        if (frame == 0) {
            if (dim == 'S') Ellipse(dc, x - r, y - r, x + r + 1, y + r + 1);
            else Rectangle(dc, x - r - 4, y - r + 2, x + r + 5, y + r - 1);
        } else if (frame == 1) {
            pt[0].x = x; pt[0].y = y - r - 3; pt[1].x = x + r + 3; pt[1].y = y;
            pt[2].x = x; pt[2].y = y + r + 3; pt[3].x = x - r - 3; pt[3].y = y; Polygon(dc, pt, 4);
        } else if (frame == 2) Rectangle(dc, x - r, y - r, x + r + 1, y + r + 1);
        else { quatrefoil(pt, &n, x, y, r + 2, 0); Polygon(dc, pt, n); }
    }
    SelectObject(dc, ob);
    DeleteObject(br);
    /* function icons for common types */
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    if (dim == 'G') {
        int a = r - 2;
        if (!strncmp(fn, "U-C-I", 5)) { MoveToEx(dc, x - a - 2, y - a + 3, NULL); LineTo(dc, x + a + 3, y + a - 2);
                                        MoveToEx(dc, x - a - 2, y + a - 2, NULL); LineTo(dc, x + a + 3, y - a + 3); }
        else if (!strncmp(fn, "U-C-A", 5)) Ellipse(dc, x - a, y - a / 2, x + a + 1, y + a / 2 + 1);
        else if (!strncmp(fn, "U-C-F", 5)) { HBRUSH b2 = (HBRUSH)SelectObject(dc, GetStockObject(BLACK_BRUSH));
                                             Ellipse(dc, x - 3, y - 3, x + 4, y + 4); SelectObject(dc, b2); }
        else if (!strncmp(fn, "U-C-R", 5)) { MoveToEx(dc, x - a - 2, y + a - 2, NULL); LineTo(dc, x + a + 3, y - a + 3); }
        else if (!strncmp(fn, "U-C-E", 5)) { MoveToEx(dc, x - 5, y + 3, NULL); LineTo(dc, x - 5, y - 3); LineTo(dc, x + 5, y - 3);
                                             LineTo(dc, x + 5, y + 3); MoveToEx(dc, x, y - 3, NULL); LineTo(dc, x, y + 3); }
        else if (!strncmp(fn, "U-C-V", 5) || !strncmp(fn, "U-C-VR", 6)) {
            POINT t[3]; t[0].x = x - 7; t[0].y = y - 4; t[1].x = x - 7; t[1].y = y + 4; t[2].x = x; t[2].y = y; Polygon(dc, t, 3);
            t[0].x = x + 7; t[1].x = x + 7; Polygon(dc, t, 3); }
        else if (!strncmp(fn, "U-S-M", 5) || !strncmp(fn, "U-C-M", 5)) {
            MoveToEx(dc, x, y - a + 1, NULL); LineTo(dc, x, y + a); MoveToEx(dc, x - a + 1, y, NULL); LineTo(dc, x + a, y); }
        else if (!strncmp(fn, "E-V", 3)) { Rectangle(dc, x - 6, y - 3, x + 7, y + 3); Ellipse(dc, x - 6, y + 2, x - 1, y + 7);
                                          Ellipse(dc, x + 2, y + 2, x + 7, y + 7); }
        else if (!strncmp(fn, "U-C", 3) && !fn[3]) { /* plain combat unit: nothing */ }
    } else if (dim == 'A') {
        if (!strncmp(fn, "M-F", 3) || !strncmp(fn, "C-F", 3)) { MoveToEx(dc, x - 7, y - 2, NULL); LineTo(dc, x + 8, y - 2);
                                                                MoveToEx(dc, x, y - 7, NULL); LineTo(dc, x, y + 3); }
        else if (!strncmp(fn, "M-H", 3) || !strncmp(fn, "C-H", 3)) {
            POINT t[3]; t[0].x = x - 7; t[0].y = y - 6; t[1].x = x - 7; t[1].y = y + 1; t[2].x = x; t[2].y = y - 2; Polygon(dc, t, 3);
            t[0].x = x + 7; t[1].x = x + 7; Polygon(dc, t, 3); }
    }
    SelectObject(dc, op);
    DeleteObject(pen);
}

/* premultiplied ARGB icon -> output buffer (no msimg32 needed) */
static void blend_icon(const TAKICON *ic, int cx, int cy, int stale)
{
    int x, y, x0 = cx - ic->w / 2, y0 = cy - ic->h / 2;
    GdiFlush();
    for (y = 0; y < ic->h; y++) {
        int oy = y0 + y;
        if (oy < 0 || oy >= outH) continue;
        for (x = 0; x < ic->w; x++) {
            int ox = x0 + x;
            unsigned long s = ic->px[y * ic->w + x], d, a, r, g, b;
            if (ox < 0 || ox >= outW) continue;
            a = s >> 24;
            if (!a) continue;
            r = (s >> 16) & 0xFF; g = (s >> 8) & 0xFF; b = s & 0xFF;
            if (stale) { unsigned long l = (r * 30 + g * 59 + b * 11) / 100; r = g = b = (l + a * 128 / 255) / 2; }
            if (cfg.night) { r = r * 70 / 100 + a * 20 / 255; g = g * 20 / 100; b = b * 20 / 100; }
            d = outPx[oy * outW + ox];
            r += (((d >> 16) & 0xFF) * (255 - a)) / 255;
            g += (((d >> 8) & 0xFF) * (255 - a)) / 255;
            b += ((d & 0xFF) * (255 - a)) / 255;
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            outPx[oy * outW + ox] = (r << 16) | (g << 8) | b;
        }
    }
}

/* ---------------- HUD / tools ---------------- */
static void nice_step(double km, int miles, double *stepKm, char *label)
{
    static const double nice[] = { 0.01, 0.02, 0.05, 0.1, 0.2, 0.25, 0.5, 1, 2, 5, 10, 20, 25, 50, 100, 200, 500, 1000 };
    double unit = miles ? 1.609344 : 1.0, v = km / unit, best = nice[0];
    int i;
    for (i = 0; i < (int)(sizeof nice / sizeof nice[0]); i++) if (nice[i] <= v) best = nice[i];
    *stepKm = best * unit;
    if (miles) { if (best < 0.2) sprintf(label, "%.0f ft", best * 5280); else sprintf(label, "%g mi", best); }
    else { if (best < 1) sprintf(label, "%.0f m", best * 1000); else sprintf(label, "%g km", best); }
}

static void text_box(HDC dc, int x, int y, const char *s, COLORREF fg, COLORREF bg, int right)
{
    SIZE sz;
    RECT rc;
    HBRUSH b;
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    if (right) x -= sz.cx + 8;
    rc.left = x; rc.top = y; rc.right = x + sz.cx + 8; rc.bottom = y + sz.cy + 4;
    if (cfg.night && GetRValue(bg) + GetGValue(bg) + GetBValue(bg) > 240) {
        /* bright day-colour label (R&B, hints, nav): dim red so it doesn't flash at night */
        bg = RGB(60, 0, 0);
        fg = RGB(255, 90, 90);
    }
    b = CreateSolidBrush(bg);
    FillRect(dc, &rc, b);
    DeleteObject(b);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    TextOutA(dc, x + 4, y + 2, s, (int)strlen(s));
}

static void make_fonts(void)
{
    if (fBig) return;
    fBig = CreateFontA(-30, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
    fMid = CreateFontA(-16, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
    fSmall = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}

/* big direction arrow at the bottom of the map (navigation and routes); rel = degrees, 0 = up */
static void draw_arrow(HDC dc, int ax, int ay, int R, double rel)
{
    POINT t[7];
    double a = (rel - 90) * PI / 180.0, ca = cos(a), sa = sin(a), px2 = -sa, py2 = ca;
    HBRUSH b = CreateSolidBrush(cfg.night ? RGB(160, 30, 30) : RGB(0, 140, 255)), ob;
    t[0].x = ax + (int)(ca * R);                      t[0].y = ay + (int)(sa * R);
    t[1].x = ax + (int)(-ca * 4 + px2 * 16);          t[1].y = ay + (int)(-sa * 4 + py2 * 16);
    t[2].x = ax + (int)(-ca * 4 + px2 * 6);           t[2].y = ay + (int)(-sa * 4 + py2 * 6);
    t[3].x = ax + (int)(-ca * R + px2 * 6);           t[3].y = ay + (int)(-sa * R + py2 * 6);
    t[4].x = ax + (int)(-ca * R - px2 * 6);           t[4].y = ay + (int)(-sa * R - py2 * 6);
    t[5].x = ax + (int)(-ca * 4 - px2 * 6);           t[5].y = ay + (int)(-sa * 4 - py2 * 6);
    t[6].x = ax + (int)(-ca * 4 - px2 * 16);          t[6].y = ay + (int)(-sa * 4 - py2 * 16);
    ob = (HBRUSH)SelectObject(dc, b);
    SelectObject(dc, GetStockObject(BLACK_PEN));
    Polygon(dc, t, 7);
    SelectObject(dc, ob); DeleteObject(b);
}

/* the route being followed: line, waypoints */
static void draw_route_line(HDC dc, int W, int H)
{
    int i;
    double x, y, px = 0, py = 0;
    HPEN p, o2;
    if (!routeOn || rtAct.npts < 2) return;
    p = CreatePen(PS_SOLID, cfg.bigButtons ? 7 : 5, cfg.night ? RGB(150, 0, 0) : RGB(0, 110, 255));
    o2 = (HPEN)SelectObject(dc, p);
    for (i = 0; i < rtAct.npts; i++) {
        w2s(rtAct.pts[i * 2], rtAct.pts[i * 2 + 1], &x, &y);
        if (i) seg(dc, px, py, x, y, W, H);
        px = x; py = y;
    }
    SelectObject(dc, o2); DeleteObject(p);
    for (i = 0; i < rtAct.nwp; i++) {
        w2s(rtAct.wp[i].lat, rtAct.wp[i].lon, &x, &y);
        if (x < -20 || y < -20 || x > W + 20 || y > H + 20) continue;
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        SelectObject(dc, GetStockObject(BLACK_PEN));
        Ellipse(dc, (int)x - 6, (int)y - 6, (int)x + 7, (int)y + 7);
        text_box(dc, (int)x + 8, (int)y - 8, rtAct.wp[i].name, RGB(0, 0, 0), cfg.night ? RGB(120, 40, 40) : RGB(190, 220, 255), 0);
    }
    if (rtAct.kind == RT_ROAD) {          /* destination flag */
        w2s(rtAct.destLat, rtAct.destLon, &x, &y);
        SelectObject(dc, GetStockObject(BLACK_PEN));
        MoveToEx(dc, (int)x, (int)y, NULL); LineTo(dc, (int)x, (int)y - 22);
        {
            HBRUSH b = CreateSolidBrush(RGB(0, 170, 60)), ob = (HBRUSH)SelectObject(dc, b);
            POINT f[3];
            f[0].x = (int)x; f[0].y = (int)y - 22; f[1].x = (int)x + 14; f[1].y = (int)y - 17; f[2].x = (int)x; f[2].y = (int)y - 12;
            Polygon(dc, f, 3);
            SelectObject(dc, ob); DeleteObject(b);
        }
    }
}

/* ---- map labels: queued while the symbols are drawn, then placed in priority order.
   cfg.mapLabels: 0 = all, 1 = auto (skip a label that would overlap one already shown), 2 = off
   (only the selected contact keeps its name). Priority: 0 me, 1 selected, 2 contacts, 3 drawings,
   4 overlay points. */
typedef struct { int x, y, prio, box; COLORREF fg, bg; char s[96]; } MAPLAB;
#define MAXLAB 600
static MAPLAB mlab[MAXLAB];
static int nmlab;
static void lab_add(int x, int y, const char *s, COLORREF fg, COLORREF bg, int box, int prio)
{
    MAPLAB *l;
    if (!s || !s[0] || nmlab >= MAXLAB) return;
    l = &mlab[nmlab++];
    l->x = x; l->y = y; l->fg = fg; l->bg = bg; l->box = box; l->prio = prio;
    lstrcpynA(l->s, s, sizeof l->s);
}
static void lab_flush(HDC dc)
{
    static RECT done[MAXLAB];
    int nd = 0, p, i, k;
    for (p = 0; p <= 4; p++)
        for (i = 0; i < nmlab; i++) {
            MAPLAB *l = &mlab[i];
            SIZE sz;
            RECT r;
            int clash = 0;
            if (l->prio != p) continue;
            if (cfg.mapLabels == 2 && p != 1) continue;
            GetTextExtentPoint32A(dc, l->s, (int)strlen(l->s), &sz);
            r.left = l->x - 2; r.top = l->y - 1;
            r.right = l->x + sz.cx + (l->box ? 8 : 0) + 2; r.bottom = l->y + sz.cy + (l->box ? 4 : 0) + 1;
            if (cfg.mapLabels == 1 && p > 1)
                for (k = 0; k < nd && !clash; k++)
                    clash = r.left < done[k].right && done[k].left < r.right && r.top < done[k].bottom && done[k].top < r.bottom;
            if (clash) continue;
            if (nd < MAXLAB) done[nd++] = r;
            if (l->box) text_box(dc, l->x, l->y, l->s, l->fg, l->bg, 0);
            else { SetTextColor(dc, l->fg); TextOutA(dc, l->x, l->y, l->s, (int)strlen(l->s)); }
        }
    nmlab = 0;
}

static void draw_overlay_layer(HDC dc)
{
    int i;
    double x, y, lat, lon, hdg, spd;
    const char *how;
    COLORREF fg = cfg.night ? RGB(255, 70, 70) : RGB(0, 0, 0), bg = cfg.night ? RGB(25, 0, 0) : RGB(255, 255, 240);
    DWORD now = GetTickCount();
    int big = cfg.bigButtons;
    int moving = gps_heading(&hdg, &spd);
    char s[160], m[40], d1[32];
    HFONT of = (HFONT)SelectObject(dc, fSmall);

    SetBkMode(dc, TRANSPARENT);
    /* overlay points */
    for (i = 0; i < novs; i++) {
        OVITEM *it = &ovs[i].it;
        if (it->kind != OV_POINT) continue;
        w2s(it->pts[0], it->pts[1], &x, &y);
        if (x < -40 || y < -40 || x > W + 40 || y > H + 40) continue;
        {
            HBRUSH b = CreateSolidBrush(dimc(it->color == 0xFFFFFFFFUL ? RGB(200, 0, 200) : (COLORREF)it->color));
            HBRUSH ob = (HBRUSH)SelectObject(dc, b);
            HPEN op = (HPEN)SelectObject(dc, GetStockObject(BLACK_PEN));
            Ellipse(dc, (int)x - 5, (int)y - 5, (int)x + 6, (int)y + 6);
            SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(b);
            lab_add((int)x + 8, (int)y - 7, it->name, fg, 0, 0, 4);
        }
    }
    /* drawing labels */
    for (i = 0; i < nshapes; i++) {
        SHAPE *sh = &shapes[i];
        double la = sh->kind == SH_CIRCLE ? sh->clat : sh->pts[0], lo = sh->kind == SH_CIRCLE ? sh->clon : sh->pts[1];
        if (!sh->name[0] || (sh->kind != SH_CIRCLE && sh->npts < 1)) continue;
        w2s(la, lo, &x, &y);
        if (x < -40 || y < -40 || x > W + 40 || y > H + 40) continue;
        SetTextColor(dc, cfg.night ? RGB(255, 80, 80) : RGB(0, 0, 0));
        {
            char lab[90];
            sprintf(lab, "%s%s", sh->name, sh->fence ? " [fence]" : "");
            lab_add((int)x + 6, (int)y - 8, lab, fg, cfg.night ? RGB(25, 0, 0) : RGB(255, 255, 220), 1, 3);
        }
    }
    draw_route_line(dc, W, H);
    /* drawing in progress */
    if (drawMode) {
        HPEN p = CreatePen(PS_SOLID, 3, RGB(255, 0, 255)), o2 = (HPEN)SelectObject(dc, p);
        double px = 0, py = 0, cx2;
        int k;
        char hint[160];
        for (k = 0; k < drawN; k++) {
            w2s(drawPts[k * 2], drawPts[k * 2 + 1], &x, &y);
            if (k) seg(dc, px, py, x, y, W, H);
            SelectObject(dc, GetStockObject(WHITE_BRUSH));
            Rectangle(dc, (int)x - 4, (int)y - 4, (int)x + 5, (int)y + 5);
            px = x; py = y;
        }
        if (drawN > 0 && curX >= 0) {
            if (drawMode == 4) {
                double la2, lo2, km, b;
                w2s(drawPts[0], drawPts[1], &x, &y);
                s2w(curX, curY, &la2, &lo2);
                dist_brg(drawPts[0], drawPts[1], la2, lo2, &km, &b);
                cx2 = sqrt((curX - x) * (curX - x) + (curY - y) * (curY - y));
                SelectObject(dc, GetStockObject(NULL_BRUSH));
                if (cx2 < 6000) Ellipse(dc, (int)(x - cx2), (int)(y - cx2), (int)(x + cx2), (int)(y + cx2));
                fmt_dist(km, cfg.miles, d1);
            } else if (drawMode == 3) {
                w2s(drawPts[0], drawPts[1], &x, &y);
                seg(dc, x, y, curX, y, W, H); seg(dc, curX, y, curX, curY, W, H);
                seg(dc, curX, curY, x, curY, W, H); seg(dc, x, curY, x, y, W, H);
            } else seg(dc, px, py, curX, curY, W, H);
        }
        SelectObject(dc, o2); DeleteObject(p);
        sprintf(hint, "%s: %s", drawMode == 1 ? "LINE" : drawMode == 2 ? "AREA" : drawMode == 3 ? "BOX" : drawMode == 5 ? "ROUTE" : "CIRCLE",
                drawMode == 3 ? "tap two corners" : drawMode == 4 ? (drawN ? d1 : "tap the center, then the edge") :
                drawN < (drawMode == 2 ? 3 : 2) ? "tap points" : "tap more points, tap DRAW or the first point to finish");
        SelectObject(dc, fMid);
        text_box(dc, W / 2 - 150, H - 60, hint, RGB(0, 0, 0), RGB(255, 170, 255), 0);
        SelectObject(dc, fSmall);
    }
    /* range rings */
    my_pos(&lat, &lon, &how);
    if (cfg.rings) {
        double mpp = meters_per_px(), stepKm, cx, cy;
        char lab[24];
        int k;
        HPEN pen = CreatePen(PS_DOT, 1, cfg.night ? RGB(220, 50, 50) : RGB(200, 0, 0)), op;
        nice_step((H < W ? H : W) / 7.0 * mpp / 1000.0, cfg.miles, &stepKm, lab);
        w2s(lat, lon, &cx, &cy);
        op = (HPEN)SelectObject(dc, pen);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        for (k = 1; k <= 4; k++) {
            double rp = stepKm * k * 1000.0 / mpp;
            if (rp > 6000) break;
            Ellipse(dc, (int)(cx - rp), (int)(cy - rp), (int)(cx + rp), (int)(cy + rp));
            {
                char t[32];
                if (cfg.miles) sprintf(t, "%g mi", stepKm * k / 1.609344); else sprintf(t, "%g km", stepKm * k);
                if (stepKm * k < (cfg.miles ? 0.3218 : 1.0)) {
                    if (cfg.miles) sprintf(t, "%.0f ft", stepKm * k / 1.609344 * 5280); else sprintf(t, "%.0f m", stepKm * k * 1000);
                }
                SetTextColor(dc, cfg.night ? RGB(220, 50, 50) : RGB(200, 0, 0));
                TextOutA(dc, (int)cx + 3, (int)(cy - rp) + 1, t, (int)strlen(t));
            }
        }
        SelectObject(dc, op);
        DeleteObject(pen);
    }
    /* contacts */
    for (i = 0; i < ncon; i++) {
        CONTACT *c = &con[i];
        int stale = (long)(now - c->stale) > 0;
        w2s(c->lat, c->lon, &x, &y);
        if (x < -60 || y < -60 || x > W + 60 || y > H + 60) continue;
        {
            const TAKICON *ic = c->iconPath[0] ? icon_get(c->iconPath) : NULL;
            if (ic) blend_icon(ic, (int)x, (int)y, stale);
            else if (c->hasColor && !strncmp(c->type, "b-m-p-s", 7)) {         /* spot map */
                COLORREF col = RGB((c->color >> 16) & 0xFF, (c->color >> 8) & 0xFF, c->color & 0xFF);
                HBRUSH b2 = CreateSolidBrush(stale ? RGB(170, 170, 170) : dimc(col)), o2 = (HBRUSH)SelectObject(dc, b2);
                HPEN p2 = (HPEN)SelectObject(dc, GetStockObject(BLACK_PEN));
                Ellipse(dc, (int)x - 7, (int)y - 7, (int)x + 8, (int)y + 8);
                SelectObject(dc, p2); SelectObject(dc, o2); DeleteObject(b2);
            } else draw_symbol(dc, (int)x, (int)y, c->type, c->team, stale, big);
        }
        if (!strcmp(c->uid, selUid)) {
            HPEN p = CreatePen(PS_SOLID, 2, RGB(255, 0, 0)), o2 = (HPEN)SelectObject(dc, p);
            SelectObject(dc, GetStockObject(NULL_BRUSH));
            Ellipse(dc, (int)x - 17, (int)y - 17, (int)x + 18, (int)y + 18);
            SelectObject(dc, o2); DeleteObject(p);
        }
        lab_add((int)x + (big ? 17 : 14), (int)y - 7, c->cs, stale ? RGB(120, 120, 120) : fg, 0, 0,
                !strcmp(c->uid, selUid) ? 1 : 2);
    }
    /* alerts */
    for (i = 0; i < nalerts; i++) {
        w2s(alerts[i].lat, alerts[i].lon, &x, &y);
        if (x < -60 || y < -60 || x > W + 60 || y > H + 60) continue;
        if (blink & 1) {
            HPEN p = CreatePen(PS_SOLID, 4, RGB(255, 0, 0)), o2 = (HPEN)SelectObject(dc, p);
            SelectObject(dc, GetStockObject(NULL_BRUSH));
            Ellipse(dc, (int)x - 24, (int)y - 24, (int)x + 25, (int)y + 25);
            SelectObject(dc, o2); DeleteObject(p);
        }
    }
    /* self: circle + heading arrow */
    w2s(lat, lon, &x, &y);
    if (x > -60 && y > -60 && x < W + 60 && y < H + 60) {
        int ix = (int)x, iy = (int)y, R = big ? 11 : 9;
        HBRUSH br = CreateSolidBrush(dimc(team_color(cfg.team))), ob = (HBRUSH)SelectObject(dc, br);
        HPEN pen = CreatePen(PS_SOLID, 2, cfg.night ? RGB(255, 80, 80) : RGB(0, 0, 0)), op = (HPEN)SelectObject(dc, pen);
        Ellipse(dc, ix - R, iy - R, ix + R + 1, iy + R + 1);
        if (moving || cfg.trackUp) {
            double a = ((rotOn ? 0 : hdg) - 90) * PI / 180.0, a1 = a + 2.6, a2 = a - 2.6;
            POINT t[3];
            t[0].x = ix + (int)(cos(a) * (R + 12)); t[0].y = iy + (int)(sin(a) * (R + 12));
            t[1].x = ix + (int)(cos(a1) * (R + 2)); t[1].y = iy + (int)(sin(a1) * (R + 2));
            t[2].x = ix + (int)(cos(a2) * (R + 2)); t[2].y = iy + (int)(sin(a2) * (R + 2));
            Polygon(dc, t, 3);
        }
        SelectObject(dc, op); DeleteObject(pen);
        SelectObject(dc, ob); DeleteObject(br);
        lab_add(ix + R + 6, iy + 4, cfg.callsign, fg, 0, 0, 0);
    }
    lab_flush(dc);
    /* measure (R&B) */
    if (measureState >= 2) {
        double ax, ay, bx, by, km, brg, la2 = measB[0], lo2 = measB[1];
        HPEN p = CreatePen(PS_SOLID, 3, cfg.night ? RGB(200, 50, 20) : RGB(255, 140, 0)), o2;
        w2s(measA[0], measA[1], &ax, &ay);
        if (measureState == 2) {
            if (curX < 0) la2 = measA[0], lo2 = measA[1];
            else s2w(curX, curY, &la2, &lo2);
        }
        w2s(la2, lo2, &bx, &by);
        o2 = (HPEN)SelectObject(dc, p);
        seg(dc, ax, ay, bx, by, W, H);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, (int)ax - 5, (int)ay - 5, (int)ax + 6, (int)ay + 6);
        SelectObject(dc, o2); DeleteObject(p);
        dist_brg(measA[0], measA[1], la2, lo2, &km, &brg);
        fmt_dist(km, cfg.miles, d1);
        sprintf(s, "%s  %03.0f\xB0 %s", d1, brg, compass8(brg));
        SelectObject(dc, fMid);
        text_box(dc, (int)((ax + bx) / 2) + 8, (int)((ay + by) / 2) - 10, s, RGB(0, 0, 0), RGB(255, 200, 120), 0);
        SelectObject(dc, fSmall);
    } else if (measureState == 1) {
        SelectObject(dc, fMid);
        text_box(dc, W / 2 - 110, H - 60, "R&B: tap the start point", RGB(0, 0, 0), RGB(255, 200, 120), 0);
        SelectObject(dc, fSmall);
    }

    /* navigation */
    if (navOn) {
        double km, brg, sx, sy, tx, ty;
        int ci = navUid[0] ? contact_find(navUid) : -1;
        if (ci >= 0) { navLat = con[ci].lat; navLon = con[ci].lon; }
        my_pos(&lat, &lon, &how);
        dist_brg(lat, lon, navLat, navLon, &km, &brg);
        w2s(lat, lon, &sx, &sy);
        w2s(navLat, navLon, &tx, &ty);
        {
            HPEN p = CreatePen(PS_DASH, 1, RGB(0, 160, 255)), o2 = (HPEN)SelectObject(dc, p);
            SetBkMode(dc, TRANSPARENT);
            seg(dc, sx, sy, tx, ty, W, H);
            SelectObject(dc, o2); DeleteObject(p);
            p = CreatePen(PS_SOLID, 3, RGB(0, 160, 255)); o2 = (HPEN)SelectObject(dc, p);
            SelectObject(dc, GetStockObject(NULL_BRUSH));
            if (tx > -60 && ty > -60 && tx < W + 60 && ty < H + 60) Ellipse(dc, (int)tx - 14, (int)ty - 14, (int)tx + 15, (int)ty + 15);
            SelectObject(dc, o2); DeleteObject(p);
        }
        {
            /* arrow: relative to travel when moving, else relative to screen up */
            double rel = moving ? brg - hdg : brg - (rotOn ? rotDeg : 0);
            int ax = W / 2, ay = H - (cfg.bigButtons ? 120 : 100), R = 28;
            char line1[120], turn[40];
            while (rel > 180) rel -= 360;
            while (rel < -180) rel += 360;
            draw_arrow(dc, ax, ay, R, rel);
            fmt_dist(km, cfg.miles, d1);
            if (km * 1000 < 30) {
                strcpy(turn, "ARRIVED");
                if (GetTickCount() - navArrivedBeep > 15000) { navArrivedBeep = GetTickCount(); alert_sound(A_ARRIVE); }
            } else if (!moving) strcpy(turn, "");
            else if (fabs(rel) < 12) strcpy(turn, "AHEAD");
            else if (fabs(rel) > 160) strcpy(turn, "BEHIND YOU");
            else sprintf(turn, "TURN %s %.0f\xB0", rel > 0 ? "RIGHT" : "LEFT", fabs(rel));
            sprintf(line1, "TO %.30s  %s  %03.0f\xB0 %s", navName, d1, brg, compass8(brg));
            SelectObject(dc, fMid);
            text_box(dc, ax - 140, ay + R + 6, line1, fg, bg, 0);
            if (turn[0]) { SelectObject(dc, fBig); text_box(dc, ax + R + 10, ay - 18, turn, fg, bg, 0); }
            SelectObject(dc, fSmall);
        }
    }
    /* following a route */
    if (routeOn && rtAct.npts >= 2) {
        int ax = W / 2, ay = H - (cfg.bigButtons ? 120 : 100), R = 28;
        char l1[220], l2[160], d2[32];
        double tla, tlo, km, brg, rel;
        my_pos(&lat, &lon, &how);
        if (rtAct.kind == RT_LEGS) { tla = rtAct.wp[rtState.leg].lat; tlo = rtAct.wp[rtState.leg].lon; }
        else route_point_at(&rtAct, rtAct.progress + 60, &tla, &tlo);
        dist_brg(lat, lon, tla, tlo, &km, &brg);
        rel = moving ? brg - hdg : brg - (rotOn ? rotDeg : 0);
        while (rel > 180) rel -= 360;
        while (rel < -180) rel += 360;
        draw_arrow(dc, ax, ay, R, rel);
        if (rtAct.kind == RT_LEGS) {
            fmt_dist(km, cfg.miles, d1);
            sprintf(l1, "TO %.30s  %s  %03.0f\xB0 %s", rtAct.wp[rtState.leg].name, d1, brg, compass8(brg));
            fmt_dist(rtState.left / 1000.0, cfg.miles, d2);
            sprintf(l2, "Point %d of %d   %s to the end", rtState.leg + 1, rtAct.nwp, d2);
        } else {
            int nx = rtState.next;
            long mins = rtAct.totalM > 0 ? (long)(rtAct.totalS * rtState.left / rtAct.totalM / 60 + 0.5) : 0;
            if (nx >= 0 && nx < rtAct.nsteps) {
                fmt_dist(rtState.toNext / 1000.0, cfg.miles, d1);
                if (rtState.toNext < 60) sprintf(l1, "NOW: %.100s", rtAct.steps[nx].text);
                else sprintf(l1, "In %s: %.100s", d1, rtAct.steps[nx].text);
            } else strcpy(l1, "Follow the route");
            fmt_dist(rtState.left / 1000.0, cfg.miles, d2);
            if (rtState.off > 80) { fmt_dist(rtState.off / 1000.0, cfg.miles, d1); sprintf(l2, "Off the route (%s away)", d1); }
            else if (mins >= 60) sprintf(l2, "%s to go   about %ld h %02ld min", d2, mins / 60, mins % 60);
            else sprintf(l2, "%s to go   about %ld min", d2, mins < 1 ? 1 : mins);
        }
        SelectObject(dc, fMid);
        text_box(dc, ax - 170, ay + R + 6, l1, fg, bg, 0);
        SelectObject(dc, fSmall);
        text_box(dc, ax - 170, ay + R + 28, l2, fg, bg, 0);
    }
    /* HUD: position top-left */
    my_pos(&lat, &lon, &how);
    to_mgrs(lat, lon, m);
    SelectObject(dc, fMid);
    sprintf(s, "%s  %s", cfg.callsign, m);
    text_box(dc, 6, 6, s, fg, bg, 0);
    sprintf(s, "%.5f, %.5f  %s", lat, lon,
            !cfg.gps ? "MANUAL" : gps_fresh() ? "GPS" : "GPS NO FIX");
    SelectObject(dc, fSmall);
    text_box(dc, 6, 30, s, fg, bg, 0);
    /* speed / heading top-right */
    if (cfg.gps) {
        double mph = spd * 2.236936, kph = spd * 3.6;
        SelectObject(dc, fBig);
        if (gps_fresh() && spd >= 0) sprintf(s, "%.0f %s", cfg.miles ? mph : kph, cfg.miles ? "MPH" : "KM/H");
        else strcpy(s, "-- MPH");
        text_box(dc, W - 6, 6, s, fg, bg, 1);
        SelectObject(dc, fMid);
        if (moving) sprintf(s, "%03.0f\xB0 %s", hdg, compass8(hdg)); else strcpy(s, "---\xB0");
        text_box(dc, W - 6, 46, s, fg, bg, 1);
        SelectObject(dc, fSmall);
    }
    /* north arrow when rotated */
    if (rotOn) {
        int cx = W - 30, cy = cfg.gps ? 100 : 30;
        double a = (-rotDeg - 90) * PI / 180.0;
        POINT t[3];
        HBRUSH b = CreateSolidBrush(cfg.night ? RGB(200, 40, 40) : RGB(200, 0, 0)), ob = (HBRUSH)SelectObject(dc, b);
        t[0].x = cx + (int)(cos(a) * 16); t[0].y = cy + (int)(sin(a) * 16);
        t[1].x = cx + (int)(cos(a + 2.7) * 10); t[1].y = cy + (int)(sin(a + 2.7) * 10);
        t[2].x = cx + (int)(cos(a - 2.7) * 10); t[2].y = cy + (int)(sin(a - 2.7) * 10);
        Polygon(dc, t, 3);
        SelectObject(dc, ob); DeleteObject(b);
        SetTextColor(dc, fg);
        TextOutA(dc, cx + (int)(cos(a) * 26) - 4, cy + (int)(sin(a) * 26) - 7, "N", 1);
    }
    /* scale bar bottom-right */
    {
        double mpp = meters_per_px(), stepKm, px;
        char lab[24];
        HPEN p = CreatePen(PS_SOLID, 3, fg), o2;
        nice_step(120 * mpp / 1000.0, cfg.miles, &stepKm, lab);
        px = stepKm * 1000.0 / mpp;
        o2 = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, W - 12 - (int)px, H - 12, NULL); LineTo(dc, W - 12, H - 12);
        MoveToEx(dc, W - 12 - (int)px, H - 18, NULL); LineTo(dc, W - 12 - (int)px, H - 7);
        MoveToEx(dc, W - 12, H - 18, NULL); LineTo(dc, W - 12, H - 7);
        SelectObject(dc, o2); DeleteObject(p);
        sprintf(s, "%s   z%d", lab, mapZoom);
        text_box(dc, W - 12, H - 38, s, fg, bg, 1);
    }
    /* follow indicator */
    if (cfg.follow) text_box(dc, 6, H - 26, cfg.trackUp ? "FOLLOW  TRACK-UP" : "FOLLOW", fg, bg, 0);
    else if (cfg.trackUp) text_box(dc, 6, H - 26, "TRACK-UP", fg, bg, 0);
    /* emergency banner */
    if (nalerts > 0 || emergencyOn) {
        char t[200];
        double km, brg;
        SelectObject(dc, fMid);
        if (nalerts > 0) {
            dist_brg(lat, lon, alerts[0].lat, alerts[0].lon, &km, &brg);
            fmt_dist(km, cfg.miles, d1);
            sprintf(t, "!! %s: %s  %s %s%s", alerts[0].kind, alerts[0].from, d1, compass8(brg),
                    nalerts > 1 ? "  (+more)" : "");
        } else sprintf(t, "YOUR %s IS ACTIVE", emergencyKind);
        text_box(dc, W / 2 - 160, 64, t, RGB(255, 255, 255), (blink & 1) ? RGB(200, 0, 0) : RGB(120, 0, 0), 0);
        SelectObject(dc, fSmall);
    }
    SelectObject(dc, of);
}

static void map_paint(HWND hw)
{
    PAINTSTRUCT ps;
    RECT rc;
    HDC dc = BeginPaint(hw, &ps);
    double hdg, spd;
    int bw, bh;
    HBRUSH bg;
    RECT br;

    GetClientRect(hw, &rc);
    W = rc.right; H = rc.bottom;
    if (W < 8 || H < 8) { EndPaint(hw, &ps); return; }
    make_fonts();
    rotOn = 0;
    if (cfg.trackUp && cfg.gps) {
        gps_heading(&hdg, &spd);
        rotOn = 1;
        rotDeg = hdg;
    }
    if (rotOn) { bw = bh = (int)sqrt((double)W * W + (double)H * H) + 4; }
    else { bw = W; bh = H; }
    if (!ensure_buffers(dc, bw, bh, W, H)) { EndPaint(hw, &ps); return; }

    br.left = br.top = 0; br.right = baseW; br.bottom = baseH;
    bg = CreateSolidBrush(cfg.night ? RGB(0, 0, 0) : RGB(236, 234, 222));
    FillRect(baseDC, &br, bg);
    DeleteObject(bg);
    SelectObject(baseDC, fSmall ? fSmall : GetStockObject(DEFAULT_GUI_FONT));
    draw_tiles(baseDC);
    draw_image(baseDC);
    draw_hydro();
    if (cfg.layer == 2) draw_grid(baseDC);
    if (cfg.night && cfg.layer != 2) {                     /* red night filter: dest AND brush */
        HBRUSH nb = CreateSolidBrush(RGB(150, 36, 36)), ob = (HBRUSH)SelectObject(baseDC, nb);
        PatBlt(baseDC, 0, 0, baseW, baseH, 0x00A000C9);
        SelectObject(baseDC, ob);
        DeleteObject(nb);
    }
    draw_lines_overlays(baseDC);
    draw_shapes(baseDC);
    if (cfg.trails) {
        int i;
        for (i = 0; i < ncon; i++)
            if (con[i].trail) draw_trail(baseDC, con[i].trail, con[i].tn, con[i].tpos, TRAIL_OTHER,
                                         cfg.night ? RGB(160, 40, 40) : RGB(0, 90, 200), 2);
        draw_trail(baseDC, selfTrail, selfTn, selfTpos, TRAIL_SELF, cfg.night ? RGB(255, 80, 80) : RGB(220, 0, 0), 3);
    }

    if (rotOn) { rotate_base(); }
    else BitBlt(outDC, 0, 0, W, H, baseDC, 0, 0, SRCCOPY);
    draw_overlay_layer(outDC);
    BitBlt(dc, 0, 0, W, H, outDC, 0, 0, SRCCOPY);
    EndPaint(hw, &ps);
}

void map_load_image(void)
{
    BITMAP bm;
    if (hMapImg) { DeleteObject(hMapImg); hMapImg = NULL; }
    if (!cfg.mapimg[0]) return;
    hMapImg = (HBITMAP)LoadImageA(NULL, cfg.mapimg, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
    if (hMapImg && GetObjectA(hMapImg, sizeof bm, &bm)) { imgW = bm.bmWidth; imgH = bm.bmHeight; }
    else if (hMapImg) { DeleteObject(hMapImg); hMapImg = NULL; }
}

int map_image_loaded(void) { return hMapImg != NULL; }

void map_follow_update(void)
{
    double lat, lon;
    const char *how;
    if (!cfg.follow) return;
    my_pos(&lat, &lon, &how);
    merc_world(lat, lon, mapZoom, &mapCx, &mapCy);
    if (cfg.trackUp) {
        /* keep the vehicle in the lower third when heading-up, so you see ahead */
        double hdg, spd;
        if (gps_heading(&hdg, &spd)) {
            double r = hdg * PI / 180.0, off = 0;
            RECT rc;
            GetClientRect(hMap, &rc);
            off = rc.bottom / 4.0;
            mapCx += sin(r) * off;
            mapCy -= cos(r) * off;
        }
    }
    map_invalidate();
}

/* ---------------- input ---------------- */
static int hit_contact(int x, int y)
{
    int i, best = -1;
    double bd = 18.0 * 18.0, sx, sy;
    for (i = 0; i < ncon; i++) {
        double dd;
        w2s(con[i].lat, con[i].lon, &sx, &sy);
        dd = (sx - x) * (sx - x) + (sy - y) * (sy - y);
        if (dd < bd) { bd = dd; best = i; }
    }
    return best;
}

void map_start_draw(int mode)
{
    drawMode = mode;
    drawN = 0;
    measureState = 0;
    SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0);
    map_invalidate();
}

void map_cancel_draw(void)
{
    drawMode = 0;
    drawN = 0;
    SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0);
    map_invalidate();
}

void map_finish_draw(void)
{
    int mode = drawMode, n = drawN;
    static double pts[MAXSP * 2];
    if (!mode) return;
    memcpy(pts, drawPts, n * 2 * sizeof(double));
    drawMode = 0;
    drawN = 0;
    SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0);
    if ((mode == 1 && n >= 2) || (mode == 2 && n >= 3) || (mode >= 3 && n >= 2)) shapes_finish(mode, pts, n);
    map_invalidate();
}

static void draw_click(int x, int y)
{
    double la, lo, fx, fy;
    s2w(x, y, &la, &lo);
    if (drawMode == 2 && drawN >= 3) {               /* tap the first point to close an area */
        w2s(drawPts[0], drawPts[1], &fx, &fy);
        if ((fx - x) * (fx - x) + (fy - y) * (fy - y) < 15 * 15) { map_finish_draw(); return; }
    }
    if (drawN < MAXSP) { drawPts[drawN * 2] = la; drawPts[drawN * 2 + 1] = lo; drawN++; }
    if ((drawMode == 3 || drawMode == 4) && drawN == 2) map_finish_draw();
    map_invalidate();
}

void nav_set(double lat, double lon, const char *name, const char *uid)
{
    navOn = 1;
    navLat = lat; navLon = lon;
    scopy(navName, name && name[0] ? name : "point", sizeof navName);
    scopy(navUid, uid ? uid : "", sizeof navUid);
    diag("navigate to %s %.5f,%.5f", navName, lat, lon);
    map_invalidate();
}

void nav_clear(void) { navOn = 0; navUid[0] = 0; map_invalidate(); }

/* lat/lon box of the map on screen */
void map_view_bounds(double *s, double *w, double *n, double *e)
{
    RECT rc;
    GetClientRect(hMap, &rc);
    merc_latlon(mapCx - rc.right / 2.0, mapCy - rc.bottom / 2.0, mapZoom, n, w);
    merc_latlon(mapCx + rc.right / 2.0, mapCy + rc.bottom / 2.0, mapZoom, s, e);
}

static double seg_dist(double px, double py, double x0, double y0, double x1, double y1)
{
    double dx = x1 - x0, dy = y1 - y0, t = 0, l = dx * dx + dy * dy, qx, qy;
    if (l > 0) { t = ((px - x0) * dx + (py - y0) * dy) / l; if (t < 0) t = 0; if (t > 1) t = 1; }
    qx = x0 + t * dx; qy = y0 + t * dy;
    return sqrt((px - qx) * (px - qx) + (py - qy) * (py - qy));
}

static int hit_shape(int x, int y)
{
    int i, k;
    for (i = nshapes - 1; i >= 0; i--) {
        SHAPE *sh = &shapes[i];
        if (sh->kind == SH_CIRCLE) {
            double cx, cy, ex, ey, la, lo, r, d;
            w2s(sh->clat, sh->clon, &cx, &cy);
            dest_point(sh->clat, sh->clon, 90, sh->radius / 1000.0, &la, &lo);
            w2s(la, lo, &ex, &ey);
            r = sqrt((ex - cx) * (ex - cx) + (ey - cy) * (ey - cy));
            d = sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
            if (fabs(d - r) < 10 || d < 10) return i;
        } else {
            double px = 0, py = 0, sx, sy;
            for (k = 0; k < sh->npts; k++) {
                w2s(sh->pts[k * 2], sh->pts[k * 2 + 1], &sx, &sy);
                if (k && seg_dist(x, y, px, py, sx, sy) < 10) return i;
                px = sx; py = sy;
            }
            if (sh->kind == SH_POLY && sh->npts > 2) {
                w2s(sh->pts[0], sh->pts[1], &sx, &sy);
                if (seg_dist(x, y, px, py, sx, sy) < 10) return i;
            }
        }
    }
    return -1;
}

static void context_menu(HWND hw, int x, int y)
{
    HMENU m = CreatePopupMenu(), dm = CreatePopupMenu();
    POINT pt;
    double lat, lon;
    int ci = hit_contact(x, y), cmd, si = ci < 0 ? hit_shape(x, y) : -1;
    char t[120];
    s2w(x, y, &lat, &lon);
    if (drawMode) {
        DestroyMenu(dm);
        AppendMenuA(m, MF_STRING, IDM_DRAW_FINISH, "&Finish drawing");
        AppendMenuA(m, MF_STRING | (drawN ? 0 : MF_GRAYED), IDM_DRAW_UNDO, "&Undo last point");
        AppendMenuA(m, MF_STRING, IDM_DRAW_CANCEL, "&Cancel drawing");
        pt.x = x; pt.y = y;
        ClientToScreen(hw, &pt);
        cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hw, NULL);
        DestroyMenu(m);
        if (cmd == IDM_DRAW_FINISH) map_finish_draw();
        else if (cmd == IDM_DRAW_UNDO && drawN) { drawN--; map_invalidate(); }
        else if (cmd == IDM_DRAW_CANCEL) map_cancel_draw();
        return;
    }
    AppendMenuA(dm, MF_STRING, IDM_DROP_HOSTILE, "&Hostile");
    AppendMenuA(dm, MF_STRING, IDM_DROP_HOSTVEH, "Hostile &vehicle");
    AppendMenuA(dm, MF_STRING, IDM_DROP_UNKNOWN, "&Unknown");
    AppendMenuA(dm, MF_STRING, IDM_DROP_NEUTRAL, "&Neutral");
    AppendMenuA(dm, MF_STRING, IDM_DROP_FRIEND, "&Friendly");
    AppendMenuA(dm, MF_STRING, IDM_DROP_WAYPOINT, "&Waypoint");
    if (ci >= 0) {
        sprintf(t, "%.40s", con[ci].cs);
        AppendMenuA(m, MF_STRING | MF_GRAYED, 0, t);
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        if (!strncmp(con[ci].type, "a-f-G-U-C", 9) && !con[ci].own) AppendMenuA(m, MF_STRING, IDM_CHAT_WITH, "&Chat with...");
        AppendMenuA(m, MF_STRING, IDM_MEASURE_TO, "&Range && bearing from me");
        AppendMenuA(m, MF_STRING, IDM_NAV_CONTACT, "&Navigate to (straight line)");
        AppendMenuA(m, MF_STRING, IDM_ROUTE_CONTACT, "Road directions &to");
        if (con[ci].video[0]) AppendMenuA(m, MF_STRING, IDM_WATCH_CONTACT, "&Watch video");
        if (con[ci].photo[0]) AppendMenuA(m, MF_STRING, IDM_PHOTO_CONTACT, "View &photo");
        if (con[ci].own) AppendMenuA(m, MF_STRING, IDM_DELETE_MARKER, "&Delete marker");
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    } else if (si >= 0) {
        sprintf(t, "%.40s", shapes[si].name[0] ? shapes[si].name : "Drawing");
        AppendMenuA(m, MF_STRING | MF_GRAYED, 0, t);
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        if (shapes[si].kind != SH_LINE)
            AppendMenuA(m, MF_STRING | (shapes[si].fence ? MF_CHECKED : 0), IDM_SHAPE_FENCE, "&Geofence alerts");
        else AppendMenuA(m, MF_STRING, IDM_ROUTE_FOLLOW, "&Follow this route");
        AppendMenuA(m, MF_STRING, IDM_SHAPE_DELETE, shapes[si].own ? "&Delete drawing (for everyone)" : "&Hide drawing");
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuA(m, MF_POPUP, (UINT_PTR)dm, "&Drop marker here");
    AppendMenuA(m, MF_STRING, IDM_ROUTE_HERE, "Road &directions to here");
    AppendMenuA(m, MF_STRING, IDM_NAV_HERE, "Navigate &here (straight line)");
    if (navOn) AppendMenuA(m, MF_STRING, IDM_NAV_STOP, "&Stop navigation");
    if (routeOn) AppendMenuA(m, MF_STRING, IDM_ROUTE_STOP, "Stop the &route");
    AppendMenuA(m, MF_STRING, IDM_MEASURE_FROM, "&Measure from here");
    AppendMenuA(m, MF_STRING, IDM_CENTER_HERE, "C&enter here");
    AppendMenuA(m, MF_STRING, IDM_COPY_COORD, "C&opy coordinates");
    pt.x = x; pt.y = y;
    ClientToScreen(hw, &pt);
    cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hw, NULL);
    DestroyMenu(m);
    switch (cmd) {
    case IDM_DROP_HOSTILE:  drop_marker(lat, lon, "a-h-G", NULL); break;
    case IDM_DROP_HOSTVEH:  drop_marker(lat, lon, "a-h-G-E-V", NULL); break;
    case IDM_DROP_UNKNOWN:  drop_marker(lat, lon, "a-u-G", NULL); break;
    case IDM_DROP_NEUTRAL:  drop_marker(lat, lon, "a-n-G", NULL); break;
    case IDM_DROP_FRIEND:   drop_marker(lat, lon, "a-f-G", NULL); break;
    case IDM_DROP_WAYPOINT: drop_marker(lat, lon, "b-m-p-w", NULL); break;
    case IDM_MEASURE_FROM:  start_measure(lat, lon); break;
    case IDM_WATCH_CONTACT: if (ci >= 0) video_watch(hMain, con[ci].video, con[ci].cs); break;
    case IDM_PHOTO_CONTACT: if (ci >= 0) photos_dialog(hMain, con[ci].photo); break;
    case IDM_CENTER_HERE:   cfg.follow = 0; map_set_center(lat, lon); SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0); break;
    case IDM_COPY_COORD: {
        char mg[40], txt[100];
        HGLOBAL g;
        to_mgrs(lat, lon, mg);
        sprintf(txt, "%.6f, %.6f  (%s)", lat, lon, mg);
        if (OpenClipboard(hw)) {
            EmptyClipboard();
            g = GlobalAlloc(GMEM_MOVEABLE, strlen(txt) + 1);
            if (g) { strcpy((char *)GlobalLock(g), txt); GlobalUnlock(g); SetClipboardData(CF_TEXT, g); }
            CloseClipboard();
        }
        break; }
    case IDM_CHAT_WITH:
        if (ci >= 0) { contact_select(con[ci].uid); SendMessageA(hMain, WM_COMMAND, IDM_CHAT_WITH, 0); }
        break;
    case IDM_MEASURE_TO:
        if (ci >= 0) {
            const char *how;
            my_pos(&measA[0], &measA[1], &how);
            measB[0] = con[ci].lat; measB[1] = con[ci].lon;
            measureState = 3;
            SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0);
        }
        break;
    case IDM_DELETE_MARKER:
        if (ci >= 0) delete_own_marker(con[ci].uid);
        break;
    case IDM_NAV_CONTACT:
        if (ci >= 0) nav_set(con[ci].lat, con[ci].lon, con[ci].cs, con[ci].uid);
        break;
    case IDM_NAV_HERE: {
        char mg[40];
        to_mgrs(lat, lon, mg);
        nav_set(lat, lon, mg, NULL);
        break; }
    case IDM_NAV_STOP: nav_clear(); break;
    case IDM_ROUTE_HERE: {
        char mg[40];
        to_mgrs(lat, lon, mg);
        route_to(lat, lon, mg);
        break; }
    case IDM_ROUTE_CONTACT: if (ci >= 0) route_to(con[ci].lat, con[ci].lon, con[ci].cs); break;
    case IDM_ROUTE_STOP: route_stop(); break;
    case IDM_ROUTE_FOLLOW:
        if (si >= 0 && shapes[si].npts >= 2) route_follow_points(shapes[si].pts, shapes[si].npts, shapes[si].name[0] ? shapes[si].name : "Route");
        break;
    case IDM_SHAPE_FENCE: if (si >= 0) shape_toggle_fence(shapes[si].uid); break;
    case IDM_SHAPE_DELETE:
        if (si >= 0) {
            char uid[96];
            scopy(uid, shapes[si].uid, sizeof uid);
            if (!shapes[si].own || MessageBoxA(hMain, "Delete this drawing for everyone?", APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES)
                shape_delete_own(uid);
        }
        break;
    }
    map_invalidate();
}

static void update_cursor_status(int x, int y)
{
    double lat, lon, mlat, mlon, km, brg;
    const char *how;
    char m[40], s[160], d[32];
    s2w(x, y, &lat, &lon);
    to_mgrs(lat, lon, m);
    my_pos(&mlat, &mlon, &how);
    dist_brg(mlat, mlon, lat, lon, &km, &brg);
    fmt_dist(km, cfg.miles, d);
    sprintf(s, "Cursor %s  %.5f,%.5f  %s %03.0f\xB0", m, lat, lon, d, brg);
    status_set(4, s);
}

static LRESULT CALLBACK MapProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        SetTimer(hw, TMR_BLINK, 700, NULL);
        return 0;
    case WM_TIMER:
        if (wp == TMR_BLINK) { blink++; if (nalerts || emergencyOn) map_invalidate(); }
        if (wp == TMR_LONGPRESS) {                       /* touch: long press = right click */
            KillTimer(hw, TMR_LONGPRESS);
            if (dragging && !dragMoved) {
                ReleaseCapture();
                dragging = 0;
                context_menu(hw, pressX, pressY);
            }
        }
        return 0;
    case WM_PAINT: map_paint(hw); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
        SetFocus(hw);
        SetCapture(hw);
        dragging = 1; dragMoved = 0;
        dragX = pressX = (short)LOWORD(lp); dragY = pressY = (short)HIWORD(lp);
        SetTimer(hw, TMR_LONGPRESS, 900, NULL);
        return 0;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        curX = x; curY = y;
        if (dragging) {
            int dx = x - dragX, dy = y - dragY;
            if (abs(x - pressX) + abs(y - pressY) > 6) { dragMoved = 1; KillTimer(hw, TMR_LONGPRESS); }
            if (dragMoved) {
                double px = dx, py = dy;
                if (rotOn) {
                    double r = rotDeg * PI / 180.0, c = cos(r), s = sin(r);
                    px = dx * c - dy * s; py = dx * s + dy * c;
                }
                mapCx -= px; mapCy -= py;
                dragX = x; dragY = y;
                if (cfg.follow) { cfg.follow = 0; SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0); }
                map_invalidate();
            }
        } else {
            update_cursor_status(x, y);
            if (measureState == 2 || (drawMode && drawN)) map_invalidate();
        }
        return 0; }
    case WM_LBUTTONUP:
        KillTimer(hw, TMR_LONGPRESS);
        if (dragging) {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            ReleaseCapture();
            dragging = 0;
            if (!dragMoved) {
                if ((nalerts || emergencyOn) && y >= 60 && y <= 90 && x > W / 2 - 170 && x < W / 2 + 260) {
                    SendMessageA(hMain, WM_COMMAND, IDM_ACK_ALERTS, 0);
                } else if (drawMode) {
                    draw_click(x, y);
                } else if (measureState == 1 || measureState == 3) {
                    s2w(x, y, &measA[0], &measA[1]);
                    measureState = 2;
                } else if (measureState == 2) {
                    s2w(x, y, &measB[0], &measB[1]);
                    measureState = 3;
                } else {
                    int ci = hit_contact(x, y);
                    if (ci >= 0) contact_select(con[ci].uid);
                }
                map_invalidate();
            }
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        if (drawMode == 1 || drawMode == 2 || drawMode == 5) map_finish_draw();
        return 0;
    case WM_RBUTTONUP:
        context_menu(hw, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_MOUSEWHEEL:
        map_zoom_by((short)HIWORD(wp) > 0 ? 1 : -1);
        return 0;
    case WM_KEYDOWN:
        switch (wp) {
        case VK_ADD: case 0xBB: map_zoom_by(1); break;
        case VK_SUBTRACT: case 0xBD: map_zoom_by(-1); break;
        case VK_LEFT:  mapCx -= 80; cfg.follow = 0; map_invalidate(); break;
        case VK_RIGHT: mapCx += 80; cfg.follow = 0; map_invalidate(); break;
        case VK_UP:    mapCy -= 80; cfg.follow = 0; map_invalidate(); break;
        case VK_DOWN:  mapCy += 80; cfg.follow = 0; map_invalidate(); break;
        case VK_HOME:  SendMessageA(hMain, WM_COMMAND, IDM_CENTERME, 0); break;
        case VK_ESCAPE:
            if (drawMode) map_cancel_draw();
            else if (navOn) nav_clear();
            else { measureState = 0; SendMessageA(hMain, WM_COMMAND, IDM_UPDATE_BUTTONS, 0); map_invalidate(); }
            break;
        case VK_RETURN: if (drawMode) map_finish_draw(); break;
        case 'G': SendMessageA(hMain, WM_COMMAND, IDM_GOTO, 0); break;
        case 'L': SendMessageA(hMain, WM_COMMAND, IDM_LABELS_NEXT, 0); break;
        case 'W': SendMessageA(hMain, WM_COMMAND, IDM_WATCH, 0); break;
        }
        return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS;
    }
    return DefWindowProcA(hw, msg, wp, lp);
}

void map_register(HINSTANCE hi)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = MapProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorA(NULL, IDC_CROSS);
    wc.lpszClassName = "TAKXPMap";
    wc.style = CS_DBLCLKS;
    RegisterClassA(&wc);
}
