/* TAK98 - minimal ZIP writer (stored entries) for outgoing data packages. Portable. */
#include "portable.h"

unsigned long crc32_buf(const unsigned char *d, int n)
{
    static unsigned long tab[256];
    static int init;
    unsigned long c = 0xFFFFFFFFUL;
    int i;
    if (!init) {
        unsigned long k;
        int j;
        for (k = 0; k < 256; k++) {
            unsigned long r = k;
            for (j = 0; j < 8; j++) r = (r & 1) ? 0xEDB88320UL ^ (r >> 1) : r >> 1;
            tab[k] = r;
        }
        init = 1;
    }
    for (i = 0; i < n; i++) c = tab[(c ^ d[i]) & 0xFF] ^ (c >> 8);
    return (c ^ 0xFFFFFFFFUL) & 0xFFFFFFFFUL;
}

static void grow(unsigned char **b, int *cap, int need)
{
    if (need <= *cap) return;
    while (*cap < need) *cap = *cap ? *cap * 2 : 4096;
    *b = (unsigned char *)realloc(*b, *cap);
}

static void put16(unsigned char *p, unsigned v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }
static void put32(unsigned char *p, unsigned long v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF; }

void zipw_add(ZIPW *z, const char *name, const unsigned char *d, int n)
{
    int nl = (int)strlen(name), off = z->len;
    unsigned long crc = crc32_buf(d, n);
    unsigned char *h;
    grow(&z->buf, &z->cap, z->len + 30 + nl + n);
    if (!z->buf) return;
    h = z->buf + z->len;
    memset(h, 0, 30);
    put32(h, 0x04034b50UL); put16(h + 4, 20); put16(h + 8, 0);
    put16(h + 10, 0); put16(h + 12, 0x21);                  /* time 0, date 1980-01-01 */
    put32(h + 14, crc); put32(h + 18, n); put32(h + 22, n); put16(h + 26, nl);
    memcpy(h + 30, name, nl);
    memcpy(h + 30 + nl, d, n);
    z->len += 30 + nl + n;
    grow(&z->cd, &z->cdcap, z->cdlen + 46 + nl);
    if (!z->cd) return;
    h = z->cd + z->cdlen;
    memset(h, 0, 46);
    put32(h, 0x02014b50UL); put16(h + 4, 20); put16(h + 6, 20); put16(h + 12, 0); put16(h + 14, 0x21);
    put32(h + 16, crc); put32(h + 20, n); put32(h + 24, n); put16(h + 28, nl); put32(h + 42, off);
    memcpy(h + 46, name, nl);
    z->cdlen += 46 + nl;
    z->n++;
}

unsigned char *zipw_finish(ZIPW *z, int *len)
{
    unsigned char *e;
    int cdOff = z->len;
    grow(&z->buf, &z->cap, z->len + z->cdlen + 22);
    if (!z->buf) { free(z->cd); return NULL; }
    if (z->cdlen) memcpy(z->buf + z->len, z->cd, z->cdlen);
    z->len += z->cdlen;
    e = z->buf + z->len;
    memset(e, 0, 22);
    put32(e, 0x06054b50UL); put16(e + 8, z->n); put16(e + 10, z->n); put32(e + 12, z->cdlen); put32(e + 16, cdOff);
    z->len += 22;
    free(z->cd);
    *len = z->len;
    e = z->buf;
    memset(z, 0, sizeof *z);
    return e;
}
