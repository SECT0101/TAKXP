/* TAK XP - smooth (anti-aliased) map drawing through GDI+ when Windows has it.
 * map.c includes this after takxp.h: its line, polygon and ellipse calls then go through GDI+
 * on the map's 32-bit buffers, using the pen and brush already selected into the DC.
 * Without GDI+ (or with View > Smooth lines off) every call falls through to plain GDI. */
#ifndef AA_H
#define AA_H

int  aa_start(void);          /* load gdiplus.dll; 1 if available */
void aa_stop(void);
int  aa_available(void);
void aa_release(HDC dc);      /* forget a DC (call before its bitmap changes) */

BOOL aa_MoveToEx(HDC dc, int x, int y, LPPOINT old);
BOOL aa_LineTo(HDC dc, int x, int y);
BOOL aa_Polygon(HDC dc, const POINT *pt, int n);
BOOL aa_Polyline(HDC dc, const POINT *pt, int n);
BOOL aa_Ellipse(HDC dc, int l, int t, int r, int b);

#ifdef AA_WRAP
#define MoveToEx aa_MoveToEx
#define LineTo   aa_LineTo
#define Polygon  aa_Polygon
#define Polyline aa_Polyline
#define Ellipse  aa_Ellipse
#endif

#endif
