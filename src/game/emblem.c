/* The picture on the touch overlay's CHEAT button (touch.c): read from the owner's own game files on the phone,
 * never stored in the port. It is the red seal panel in the church room's texture sheet: arc.arc (gzip) names the
 * file data/tmp/czGB.tex as row R of the archive bgcz; data/bgcz.arc's table gives row R's offset and size; in
 * that file the seventh texture (512 x 1024, 32 bits a pixel, BGRA) holds the panel in the 256-pixel square at
 * (24, 256). It is cut out, scaled to 128 x 128 and handed back as RGBA, top row first. Any surprise (a file
 * missing, another size or format) gives nothing, and the button keeps its CHEAT label. */
#include "../runtime/rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define ARCHIVE   "bgcz"
#define FILE_NAME "data/tmp/czGB.tex"
#define TEX_INDEX 6
#define TEX_W     512
#define TEX_H     1024
#define CROP_X    24
#define CROP_Y    256
#define CROP_S    256
#define OUT_S     128

static unsigned char *read_all(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = len > 0 && len < (64 << 20) ? malloc((size_t)len) : NULL;
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) free(b), b = NULL;
    fclose(f);
    *n = b ? (size_t)len : 0;
    return b;
}

static uint16_t u16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* arc.arc: gzip; after a 16-byte header, entries of (u16 type, u16 length): 2 starts an archive (its name at +8),
 * 3 is a file in it (its row at +4, its name at +8). The row of FILE_NAME in ARCHIVE, or -1. */
static int find_row(void) {
    size_t n;
    unsigned char *gz = read_all("data/arc.arc", &n);
    if (!gz) return -1;
    size_t cap = 1 << 20;
    unsigned char *b = malloc(cap);
    z_stream z = {0};
    int row = -1;
    if (b && inflateInit2(&z, 16 + MAX_WBITS) == Z_OK) {
        z.next_in = gz, z.avail_in = (uInt)n, z.next_out = b, z.avail_out = (uInt)cap;
        int r = inflate(&z, Z_FINISH);
        size_t len = cap - z.avail_out;
        inflateEnd(&z);
        if (r == Z_STREAM_END) {
            int in_arc = 0;
            for (size_t at = 16; at + 8 <= len;) {
                uint16_t type = u16(b + at), elen = u16(b + at + 2);
                if (elen < 8 || at + elen > len) break;
                const char *name = (const char *)b + at + 8;
                size_t nmax = elen - 8;
                if (type == 2) in_arc = strnlen(name, nmax) == strlen(ARCHIVE) && !memcmp(name, ARCHIVE, strlen(ARCHIVE));
                else if (type == 3 && in_arc && strnlen(name, nmax) == strlen(FILE_NAME) && !memcmp(name, FILE_NAME, strlen(FILE_NAME))) {
                    row = u16(b + at + 4);
                    break;
                }
                at += elen;
            }
        }
    }
    free(b);
    free(gz);
    return row;
}

int game_cheat_image(unsigned char **rgba, int *w, int *h) {
    *rgba = NULL;
    int row = find_row();
    if (row < 0) { rt_log("emblem: %s not in arc.arc", FILE_NAME); return 0; }
    FILE *f = fopen("data/" ARCHIVE ".arc", "rb");
    if (!f) return 0;
    unsigned char hdr[16], ent[16];
    int ok = fread(hdr, 1, 16, f) == 16 && (uint32_t)row < u32(hdr + 4) &&
             !fseek(f, 16 + 16L * row, SEEK_SET) && fread(ent, 1, 16, f) == 16;
    uint32_t off = ok ? u32(ent) : 0, size = ok ? u32(ent + 8) : 0;
    unsigned char *file = ok && size > 0 && size < (32u << 20) ? malloc(size) : NULL;
    ok = file && !fseek(f, (long)off, SEEK_SET) && fread(file, 1, size, f) == size;
    fclose(f);
    if (!ok) { free(file); rt_log("emblem: %s unreadable", ARCHIVE ".arc"); return 0; }
    /* the textures: each header starts FF FF FF FF 00 00 00 00, then the width and height (powers of two) */
    const unsigned char *tex = NULL;
    int k = 0;
    for (uint32_t at = 0; at + 0x20 <= size && !tex; at += 4) {
        if (u32(file + at) != 0xFFFFFFFFu || u32(file + at + 4)) continue;
        unsigned tw = u16(file + at + 8), th = u16(file + at + 10);
        if (tw < 8 || th < 8 || tw > 4096 || th > 4096 || (tw & (tw - 1)) || (th & (th - 1))) continue;
        if (k++ == TEX_INDEX && tw == TEX_W && th == TEX_H && file[at + 12] == 0x20 &&
            at + 0x20 + (uint64_t)TEX_W * TEX_H * 4 <= size)
            tex = file + at + 0x20;
    }
    if (!tex) { free(file); rt_log("emblem: texture %d of %s not as expected", TEX_INDEX, FILE_NAME); return 0; }
    unsigned char *out = malloc(OUT_S * OUT_S * 4);
    if (out) {
        const int step = CROP_S / OUT_S;  /* a box filter: each output pixel the mean of step x step */
        for (int y = 0; y < OUT_S; y++)
            for (int x = 0; x < OUT_S; x++) {
                unsigned s[3] = {0, 0, 0};
                for (int j = 0; j < step; j++)
                    for (int i = 0; i < step; i++) {
                        const unsigned char *p = tex + 4 * ((CROP_Y + y * step + j) * TEX_W + CROP_X + x * step + i);
                        s[0] += p[2], s[1] += p[1], s[2] += p[0];  /* BGRA */
                    }
                unsigned char *o = out + 4 * (y * OUT_S + x);
                for (int c = 0; c < 3; c++) o[c] = (unsigned char)(s[c] / (step * step));
                o[3] = 255;
            }
        *rgba = out, *w = *h = OUT_S;
        rt_log("emblem: CHEAT's picture read from the game's own %s", FILE_NAME);
    }
    free(file);
    return out != NULL;
}
