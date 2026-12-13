/* The picture on the touch overlay's CHEAT button (touch.c): read from the owner's own game files on the phone,
 * never stored in the port. The code knows only where each candidate lies; ICON in the touch tray picks one.
 *
 * Finding a file: data/arc.arc (gzip) lists each archive (an entry of type 2, its name at +8) and its files
 * (type 3: the row at +4, the name at +8); the archive data/<name>.arc starts with a table of 16-byte rows
 * (offset, name offset, size, size). In a file, each texture's header starts FF FF FF FF 00 00 00 00 and gives the
 * width and height (powers of two) and its format: 0x18 and 0x20 are 32 bits a pixel, BGRA.
 *
 * The candidates (ICON 1-3, each in colour, then as a one-colour shape for ICON 4-6):
 *   1  the red seal panel: bgcz's data/tmp/czGB.tex, texture 6 (512x1024), the 256-pixel square at (24, 256)
 *   2  the carving on the church floor: the same file's textures 2-5 (512x512 each), its quarters, as a 2x2 square
 *   3  the sketch in the book: pic's data/pic/it/item_mtr.tex, texture 0 (512x512), the square at (140, 84), 160 wide
 * Any surprise (a file missing, another size or format) gives nothing, and the button keeps its CHEAT label. */
#include "../runtime/rt.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define OUT_S 128

static uint16_t u16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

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

/* The row of `file` in `archive`, from arc.arc, or -1. */
static int find_row(const char *archive, const char *file) {
    size_t n, cap = 1 << 20;
    unsigned char *gz = read_all("data/arc.arc", &n), *b = gz ? malloc(cap) : NULL;
    z_stream z = {0};
    int row = -1;
    if (b && inflateInit2(&z, 16 + MAX_WBITS) == Z_OK) {
        z.next_in = gz, z.avail_in = (uInt)n, z.next_out = b, z.avail_out = (uInt)cap;
        int r = inflate(&z, Z_FINISH);
        size_t len = cap - z.avail_out;
        inflateEnd(&z);
        int in_arc = 0;
        for (size_t at = 16; r == Z_STREAM_END && at + 8 <= len;) {
            uint16_t type = u16(b + at), elen = u16(b + at + 2);
            if (elen < 8 || at + elen > len) break;
            const char *name = (const char *)b + at + 8;
            size_t nmax = elen - 8;
            if (type == 2) in_arc = strnlen(name, nmax) == strlen(archive) && !memcmp(name, archive, strlen(archive));
            else if (type == 3 && in_arc && strnlen(name, nmax) == strlen(file) && !memcmp(name, file, strlen(file))) {
                row = u16(b + at + 4);
                break;
            }
            at += elen;
        }
    }
    free(b);
    free(gz);
    return row;
}

/* The whole of `file` from data/<archive>.arc (malloc'd), or NULL. */
static unsigned char *read_file(const char *archive, const char *file, uint32_t *size) {
    int row = find_row(archive, file);
    if (row < 0) { rt_log("emblem: %s not in arc.arc", file); return NULL; }
    char path[64];
    snprintf(path, sizeof path, "data/%s.arc", archive);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char hdr[16], ent[16];
    int ok = fread(hdr, 1, 16, f) == 16 && (uint32_t)row < u32(hdr + 4) &&
             !fseek(f, 16 + 16L * row, SEEK_SET) && fread(ent, 1, 16, f) == 16;
    uint32_t off = ok ? u32(ent) : 0;
    *size = ok ? u32(ent + 8) : 0;
    unsigned char *b = ok && *size > 0 && *size < (32u << 20) ? malloc(*size) : NULL;
    ok = b && !fseek(f, (long)off, SEEK_SET) && fread(b, 1, *size, f) == *size;
    fclose(f);
    if (!ok) { free(b); rt_log("emblem: %s unreadable", path); return NULL; }
    return b;
}

/* Texture `index` of a file, if it is w x h and 32 bits a pixel: its BGRA pixels, else NULL. */
static const unsigned char *texture(const unsigned char *file, uint32_t size, int index, unsigned w, unsigned h) {
    int k = 0;
    for (uint32_t at = 0; at + 0x20 <= size; at += 4) {
        if (u32(file + at) != 0xFFFFFFFFu || u32(file + at + 4)) continue;
        unsigned tw = u16(file + at + 8), th = u16(file + at + 10);
        if (tw < 8 || th < 8 || tw > 4096 || th > 4096 || (tw & (tw - 1)) || (th & (th - 1))) continue;
        if (k++ != index) continue;
        unsigned fmt = file[at + 12];
        if (tw == w && th == h && (fmt == 0x18 || fmt == 0x20) && at + 0x20 + (uint64_t)w * h * 4 <= size)
            return file + at + 0x20;
        return NULL;
    }
    return NULL;
}

/* An area average of the square (x0, y0, side s) of a BGRA picture `stride` wide into out (RGBA, OUT_S square). */
static void scale_into(unsigned char *out, const unsigned char *bgra, int stride, int x0, int y0, int s) {
    for (int y = 0; y < OUT_S; y++)
        for (int x = 0; x < OUT_S; x++) {
            int sx0 = x0 + x * s / OUT_S, sx1 = x0 + (x + 1) * s / OUT_S, sy0 = y0 + y * s / OUT_S, sy1 = y0 + (y + 1) * s / OUT_S;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            unsigned sum[3] = {0, 0, 0}, n = 0;
            for (int j = sy0; j < sy1; j++)
                for (int i = sx0; i < sx1; i++, n++) {
                    const unsigned char *p = bgra + 4 * ((size_t)j * stride + i);
                    sum[0] += p[2], sum[1] += p[1], sum[2] += p[0];
                }
            unsigned char *o = out + 4 * (y * OUT_S + x);
            for (int c = 0; c < 3; c++) o[c] = (unsigned char)(sum[c] / n);
            o[3] = 255;
        }
}

/* The one-colour shape: white where the picture's brightness stands out from its average, clear elsewhere. */
static void to_shape(unsigned char *px) {
    double mean = 0, dev = 0;
    for (int i = 0; i < OUT_S * OUT_S; i++) mean += 0.299 * px[4 * i] + 0.587 * px[4 * i + 1] + 0.114 * px[4 * i + 2];
    mean /= OUT_S * OUT_S;
    for (int i = 0; i < OUT_S * OUT_S; i++) {
        double l = 0.299 * px[4 * i] + 0.587 * px[4 * i + 1] + 0.114 * px[4 * i + 2] - mean;
        dev += l * l;
    }
    dev = sqrt(dev / (OUT_S * OUT_S)) + 1;
    for (int i = 0; i < OUT_S * OUT_S; i++) {
        double l = 0.299 * px[4 * i] + 0.587 * px[4 * i + 1] + 0.114 * px[4 * i + 2] - mean;
        double a = (fabs(l) / dev - 0.6) * 1.2;  /* the lines a little above the noise */
        px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = 255;
        px[4 * i + 3] = (unsigned char)(a < 0 ? 0 : a > 1 ? 255 : a * 255);
    }
}

int game_cheat_image_count(void) { return 6; }

int game_cheat_image(int which, unsigned char **rgba, int *w, int *h) {
    *rgba = NULL;
    if (which < 0 || which >= 6) return 0;
    int src = which % 3, shape = which >= 3;
    unsigned char *out = malloc(OUT_S * OUT_S * 4);
    uint32_t size = 0;
    unsigned char *file = NULL;
    int ok = 0;
    if (!out) return 0;
    if (src == 0 || src == 1) file = read_file("bgcz", "data/tmp/czGB.tex", &size);
    else file = read_file("pic", "data/pic/it/item_mtr.tex", &size);
    if (file && src == 0) {
        const unsigned char *t = texture(file, size, 6, 512, 1024);
        if ((ok = t != NULL)) scale_into(out, t, 512, 24, 256, 256);
    } else if (file && src == 1) {
        /* the four quarters, top left, top right, bottom left, bottom right: each into a quarter of the output */
        static unsigned char quad[512 * 512 * 4];
        const unsigned char *q[4];
        ok = 1;
        for (int i = 0; i < 4; i++) ok &= (q[i] = texture(file, size, 2 + i, 512, 512)) != NULL;
        if (ok) {
            unsigned char part[OUT_S * OUT_S * 4];
            for (int i = 0; i < 4; i++) {
                memcpy(quad, q[i], sizeof quad);
                scale_into(part, quad, 512, 0, 0, 512);  /* (scaled to OUT_S, then the quarter taken from it) */
                for (int y = 0; y < OUT_S / 2; y++)
                    for (int x = 0; x < OUT_S / 2; x++)
                        memcpy(out + 4 * ((y + (i / 2) * OUT_S / 2) * OUT_S + x + (i % 2) * OUT_S / 2),
                               part + 4 * (2 * y * OUT_S + 2 * x), 4);
            }
        }
    } else if (file && src == 2) {
        const unsigned char *t = texture(file, size, 0, 512, 512);
        if ((ok = t != NULL)) scale_into(out, t, 512, 140, 84, 160);
    }
    free(file);
    if (!ok) { free(out); rt_log("emblem: ICON %d's picture not found as expected", which + 1); return 0; }
    if (shape) to_shape(out);
    *rgba = out, *w = *h = OUT_S;
    rt_log("emblem: ICON %d read from the game's own files", which + 1);
    return 1;
}
