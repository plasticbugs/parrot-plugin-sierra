// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// screen.c -- the game's picture on the console (screen.h).
#include "screen.h"

#include <string.h>

#include "cvscale.h"
#include "font8.h"
#include "tms9918/mirror.h"
#include "tms9918/tms.h"
#include "tms9918_rgb.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define SCR_HOT __attribute__((section(".time_critical.screen")))
#else
#define SCR_HOT
#endif

#define PAT     0x0000
#define NAMES   0x1800
#define SAT     0x1B00
#define COL     0x2000
#define SPAT    0x3800
#define ROWS    24
#define FEED_T  36000           // a list's cycles for the cells fed to the mirror (it has ~41,000 after the blank)

static tms_t vdp;               // what the console should show
static mirror_t mirror;         // what it shows once the lists so far have run
static uint8_t pat[0x1800], col[0x1800];    // the bitmap as the picture has it now
static uint8_t row_dirty[ROWS]; // cell rows whose bitmap differs from vdp's
static uint8_t feed_row;        // where the feed goes on from
static uint8_t pal_tms[256];    // each palette number's console colour
static uint8_t pal_rgb[256][3];
static uint8_t ymap[192];       // each console line's source line
static int16_t yback[SCR_H];    // each source line's console line (-1: left out)
static uint32_t src_dirty[(SCR_H + 31) / 32];
static int layout = SCR_LAYOUT_EVEN, drop = 24;
static uint16_t tdist[16][16];  // how far apart two console colours look
static bool text_mode;          // the cells are text (messages), not the game's picture
static uint32_t overlay_rows;   // rows of cells the overlay has (bit n: row n)

// the pointer
static uint8_t cur_pat[2][32];  // its two 16 x 16 sprites: the dark pixels and the light
static int cur_hx, cur_hy, cur_w, cur_h;
static bool cur_have;
static int ptr_x = 160, ptr_y = 100;
static bool ptr_shown;

static void mark(uint32_t a, uint32_t n) {
    for (uint32_t blk = a >> 6; blk <= (a + n - 1) >> 6; blk++) vdp.dirty[blk >> 5] |= 1u << (blk & 31);
}

// The 1:1 view (screen_view): 256 x 192 of the picture's 320 x 200, unscaled
static bool view_on;
static int view_x, view_y;

static void make_ymap(void) {
    if (view_on) {
        for (int o = 0; o < 192; o++) ymap[o] = (uint8_t)(view_y + o);
    } else if (layout == SCR_LAYOUT_ROWS) {
        int o = 0;
        for (int y = 0; y < SCR_H && o < 192; y++)
            if (y / 8 != drop) ymap[o++] = (uint8_t)y;
    } else {
        for (int o = 0; o < 192; o++) ymap[o] = (uint8_t)(o + o / 24);   // lines 24, 49, ... left out
    }
    for (int y = 0; y < SCR_H; y++) yback[y] = -1;
    for (int o = 0; o < 192; o++) yback[ymap[o]] = (int16_t)o;
    memset(src_dirty, 0xFF, sizeof src_dirty);
}

static int rgb_dist(const uint8_t *a, const uint8_t *b) {
    const int dr = a[0] - b[0], dg = a[1] - b[1], db = a[2] - b[2];
    return 3 * dr * dr + 4 * dg * dg + 2 * db * db;
}

void screen_init(void) {
    tms_reset(&vdp);
    mirror_reset(&mirror);
    // Graphics II as the frame kernel sets it up, 16 x 16 sprites, black backdrop
    static const uint8_t R[8] = {0x02, 0xE2, 0x06, 0xFF, 0x03, 0x36, 0x07, 0x01};
    memcpy(vdp.reg, R, 8);
    memset(vdp.vram, 0, sizeof vdp.vram);
    for (int i = 0; i < 768; i++) vdp.vram[NAMES + i] = (uint8_t)i;
    for (int i = 0; i < 0x1800; i++) vdp.vram[COL + i] = 0x11;
    vdp.vram[SAT] = 0xD0;
    memset(vdp.dirty, 0xFF, sizeof vdp.dirty);
    memcpy(pat, vdp.vram + PAT, sizeof pat);
    memcpy(col, vdp.vram + COL, sizeof col);
    for (int a = 0; a < 16; a++)
        for (int b = 0; b < 16; b++) {
            const int d = rgb_dist(tms9918_rgb[a], tms9918_rgb[b]) >> 6;
            tdist[a][b] = (uint16_t)(d > 65535 ? 65535 : d);
        }
    memset(pal_tms, 1, sizeof pal_tms);
    make_ymap();
}

void screen_layout(int l) {
    layout = l;
    make_ymap();
}

void screen_drop_row(int row) {
    if (row == drop && layout == SCR_LAYOUT_ROWS) return;
    drop = row;
    make_ymap();
}

static uint8_t nearest(const uint8_t *rgb) {
    int best = 1, bd = 0x7FFFFFFF;
    for (int c = 1; c < 16; c++) {
        const int d = rgb_dist(rgb, tms9918_rgb[c]);
        if (d < bd) bd = d, best = c;
    }
    return (uint8_t)best;
}

void screen_palette(const uint8_t *rgb, int start, int n) {
    bool changed = false;
    for (int i = 0; i < n && start + i < 256; i++) {
        const uint8_t *c = rgb + 3 * i;
        uint8_t *p = pal_rgb[start + i];
        if (p[0] == c[0] && p[1] == c[1] && p[2] == c[2] && pal_tms[start + i] != 0) continue;
        memcpy(p, c, 3);
        const uint8_t t = nearest(c);
        if (t != pal_tms[start + i]) changed = true;
        pal_tms[start + i] = t;
    }
    if (changed) memset(src_dirty, 0xFF, sizeof src_dirty);
}

void screen_dirty(int y0, int y1) {
    if (y0 < 0) y0 = 0;
    if (y1 > SCR_H) y1 = SCR_H;
    for (int y = y0; y < y1; y++) src_dirty[y >> 5] |= 1u << (y & 31);
}

// 8 pixels of console colours -> a pattern byte and a colour byte
static SCR_HOT void encode8(const uint8_t *c, uint8_t *p, uint8_t *k) {
    uint8_t a = c[0], b = 0;
    int i = 1;
    for (; i < 8 && c[i] == a; i++) {}
    if (i == 8) {
        *p = 0;
        *k = (uint8_t)(a << 4 | a);
        return;
    }
    b = c[i];
    bool more = false;
    for (int j = i + 1; j < 8; j++)
        if (c[j] != a && c[j] != b) {
            more = true;
            break;
        }
    if (more) {                 // three or more: the pair that leaves the least wrong
        uint16_t seen = 0;
        uint8_t list[8];
        int n = 0;
        for (int j = 0; j < 8; j++)
            if (!(seen >> c[j] & 1)) {
                seen |= (uint16_t)(1u << c[j]);
                list[n++] = c[j];
            }
        uint32_t best = 0xFFFFFFFFu;
        for (int x = 0; x < n; x++)
            for (int y = x + 1; y < n; y++) {
                const uint8_t u = list[x], v = list[y];
                uint32_t e = 0;
                for (int j = 0; j < 8; j++) {
                    const uint16_t du = tdist[c[j]][u], dv = tdist[c[j]][v];
                    e += du < dv ? du : dv;
                }
                if (e < best) best = e, a = u, b = v;
            }
    }
    uint8_t bits = 0;
    for (int j = 0; j < 8; j++) {
        bool fg = c[j] == a;
        if (more && c[j] != a && c[j] != b) fg = tdist[c[j]][a] <= tdist[c[j]][b];
        bits = (uint8_t)(bits << 1 | fg);
    }
    *p = bits;
    *k = (uint8_t)(a << 4 | b);
}

static SCR_HOT void convert_line(const uint8_t *src, int oy) {
    if (text_mode || (overlay_rows >> (oy >> 3) & 1)) return;
    uint8_t line[256];
    uint8_t t[SCR_W];
    if (view_on) {
        for (int x = 0; x < 256; x++) line[x] = pal_tms[src[view_x + x]];
        goto encode;
    }
    for (int x = 0; x < SCR_W; x++) t[x] = pal_tms[src[x]];
    memset(line, 1, SCR_X0);
    memset(line + SCR_X0 + SCR_OUT_W, 1, 256 - SCR_X0 - SCR_OUT_W);
    uint8_t *o = line + SCR_X0;
    for (int g = 0; g < SCR_W / 4; g++) {
        const uint8_t *s = t + 4 * g;
        o[0] = s[0];
        o[1] = cvscale_pick(s[1], s[2], s[0], s[3]);
        o[2] = s[3];
        o += 3;
    }
encode:;
    const int row = oy >> 3, l = oy & 7;
    bool changed = false;
    for (int cx = 0; cx < 32; cx++) {
        uint8_t p, k;
        encode8(line + 8 * cx, &p, &k);
        const int at = (row * 32 + cx) * 8 + l;
        if (pat[at] != p || col[at] != k) {
            pat[at] = p;
            col[at] = k;
            changed = true;
        }
    }
    if (changed) row_dirty[row] = 1;
}

void screen_convert(const uint8_t *fb) {
    for (int w = 0; w < (SCR_H + 31) / 32; w++) {
        uint32_t d = src_dirty[w];
        src_dirty[w] = 0;
        while (d) {
            const int b = __builtin_ctz(d);
            d &= d - 1;
            const int y = w * 32 + b;
            if (y < SCR_H && yback[y] >= 0) convert_line(fb + y * SCR_W, yback[y]);
        }
    }
}

bool screen_busy(void) {
    for (int r = 0; r < ROWS; r++)
        if (row_dirty[r]) return true;
    return mirror.backlog != 0;
}

uint32_t screen_backlog(void) { return mirror.backlog; }

// the cost of one table's part of a cell row, sent as the mirror sends it
static uint32_t row_cost(const uint8_t *want, const uint8_t *have, uint32_t *bytes) {
    uint32_t t = 0, n = 0;
    int run_end = -100;
    for (int i = 0; i < 256; i++) {
        if (want[i] == have[i]) continue;
        n++;
        t += 31;
        if (i - run_end > 3) t += 106;
        run_end = i;
    }
    *bytes += n;
    return t;
}

static void feed(void) {
    if (mirror.backlog > 400) return;           // the mirror still has the last rows to send
    uint32_t spent = 0;
    for (int k = 0; k < ROWS; k++) {
        const int r = (feed_row + k) % ROWS;
        if (!row_dirty[r]) continue;
        const uint32_t a = (uint32_t)r * 256;
        uint32_t bytes = 0;
        const uint32_t c = row_cost(pat + a, vdp.vram + PAT + a, &bytes) + row_cost(col + a, vdp.vram + COL + a, &bytes);
        if (spent && spent + c > FEED_T) {
            feed_row = (uint8_t)r;
            return;
        }
        memcpy(vdp.vram + PAT + a, pat + a, 256);
        memcpy(vdp.vram + COL + a, col + a, 256);
        mark(PAT + a, 256);
        mark(COL + a, 256);
        row_dirty[r] = 0;
        spent += c;
    }
    feed_row = 0;
}

void screen_cursor(const uint8_t *px, int w, int h, int hot_x, int hot_y, uint8_t key) {
    memset(cur_pat, 0, sizeof cur_pat);
    if (w > 16) w = 16;
    if (h > 16) h = 16;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t v = px[y * w + x];
            if (v == key) continue;
            const uint8_t *c = pal_rgb[v];
            const int lum = 3 * c[0] + 6 * c[1] + c[2];
            const int s = lum >= 1280 ? 1 : 0;              // light: sprite 1 (white), dark: sprite 0 (black)
            // a 16 x 16 sprite's pattern: the left 8 columns' 16 bytes, then the right's
            const int byte = (x < 8 ? 0 : 16) + y, bit = 7 - (x & 7);
            cur_pat[s][byte] |= (uint8_t)(1u << bit);
        }
    cur_w = w;
    cur_h = h;
    cur_hx = hot_x;
    cur_hy = hot_y;
    cur_have = true;
    memcpy(vdp.vram + SPAT, cur_pat, sizeof cur_pat);
    mark(SPAT, sizeof cur_pat);
}

void screen_view(bool on, int x, int y) {
    if (x < 0) x = 0;
    if (x > SCR_W - 256) x = SCR_W - 256;
    if (y < 0) y = 0;
    if (y > SCR_H - 192) y = SCR_H - 192;
    if (on == view_on && (!on || (x == view_x && y == view_y))) return;
    view_on = on;
    view_x = x;
    view_y = y;
    make_ymap();                                // (every line converted again)
}

bool screen_view_on(void) { return view_on; }
int screen_view_x(void) { return view_x; }
int screen_view_y(void) { return view_y; }

int screen_x(int x) { return view_on ? x - view_x : SCR_X0 + x * 3 / 4; }
int screen_y(int y) {
    if (y < 0) return 0;
    if (y >= SCR_H) y = SCR_H - 1;
    while (y > 0 && yback[y] < 0) y--;
    return yback[y] < 0 ? 0 : yback[y];
}
int screen_src_x(int sx) {
    if (view_on) {
        if (sx < 0) sx = 0;
        if (sx > 255) sx = 255;
        return sx + view_x;
    }
    sx -= SCR_X0;
    if (sx < 0) sx = 0;
    if (sx >= SCR_OUT_W) sx = SCR_OUT_W - 1;
    return sx * 4 / 3;
}
int screen_src_y(int sy) {
    if (sy < 0) sy = 0;
    if (sy > 191) sy = 191;
    return ymap[sy];
}

void screen_pointer(int x, int y, bool shown) {
    ptr_x = x;
    ptr_y = y;
    ptr_shown = shown;
}

static void place_pointer(void) {
    uint8_t sat[12];
    int n = 0;
    const int hx = view_on ? cur_hx : cur_hx * 3 / 4;     // (the picture's hot spot: 3/4 wide in the whole view)
    const int px = screen_x(ptr_x) - hx;
    if (ptr_shown && cur_have && px >= -16 && px <= 255) {      // (outside the 1:1 view: hidden)
        const int sx = px, sy = screen_y(ptr_y) - cur_hy;
        const int ex = sx < 0 ? 0x80 : 0, x = sx < 0 ? sx + 32 : sx > 255 ? 255 : sx;
        const uint8_t y = (uint8_t)(sy - 1);
        // sprite 0 the dark pixels (black) over sprite 1 the light (white)
        sat[n++] = y; sat[n++] = (uint8_t)x; sat[n++] = 0; sat[n++] = (uint8_t)(ex | 1);
        sat[n++] = y; sat[n++] = (uint8_t)x; sat[n++] = 4; sat[n++] = (uint8_t)(ex | 15);
    }
    sat[n++] = 0xD0;
    if (memcmp(vdp.vram + SAT, sat, (size_t)n)) {
        memcpy(vdp.vram + SAT, sat, (size_t)n);
        mark(SAT, (uint32_t)n);
    }
}

size_t screen_list(const uint8_t *psg, int npsg, uint8_t *list) {
    feed();
    place_pointer();
    return mirror_frame(&mirror, &vdp, psg, npsg, list);
}

void screen_canvas(const uint8_t *px) {
    for (int oy = 0; oy < 192; oy++) {
        const int row = oy >> 3, l = oy & 7;
        for (int cx = 0; cx < 32; cx++) {
            uint8_t p, k;
            encode8(px + oy * 256 + 8 * cx, &p, &k);
            const int at = (row * 32 + cx) * 8 + l;
            if (pat[at] != p || col[at] != k) {
                pat[at] = p;
                col[at] = k;
                row_dirty[row] = 1;
            }
        }
    }
}

// ---- text: messages, and the overlay over the top rows ----------------------------------

static void cell(int c, int row, char ch, uint8_t fg, uint8_t bg) {
    if (c < 0 || c >= 32 || row < 0 || row >= ROWS) return;
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    if (ch < 32 || ch > 95) ch = '?';
    const int at = (row * 32 + c) * 8;
    for (int l = 0; l < 8; l++) {
        const uint8_t p = font8[ch - 32][l], k = (uint8_t)(fg << 4 | bg);
        if (pat[at + l] != p || col[at + l] != k) {
            pat[at + l] = p;
            col[at + l] = k;
            row_dirty[row] = 1;
        }
    }
}

void screen_text_mode(bool on) {
    if (text_mode == on) return;
    text_mode = on;
    if (!on) memset(src_dirty, 0xFF, sizeof src_dirty);
}

void screen_cls(uint8_t bg) {
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < 32; c++) cell(c, r, ' ', bg, bg);
}

void screen_print(int c, int row, const char *s, uint8_t fg, uint8_t bg) {
    for (; *s; s++, c++) cell(c, row, *s, fg, bg);
}

void screen_overlay(int row, const char *s, int sel0, int sel1, uint8_t fg, uint8_t bg, uint8_t sfg, uint8_t sbg) {
    if (row < 0 || row >= ROWS) return;
    overlay_rows |= 1u << row;
    int c = 0;
    for (; c < 32 && s[c]; c++) {
        const bool sel = c >= sel0 && c < sel1;
        cell(c, row, s[c], sel ? sfg : fg, sel ? sbg : bg);
    }
    for (; c < 32; c++) cell(c, row, ' ', fg, bg);
}

void screen_overlay_off(void) {
    if (!overlay_rows) return;
    for (int oy = 0; oy < 192; oy++)
        if (overlay_rows >> (oy >> 3) & 1) src_dirty[ymap[oy] >> 5] |= 1u << (ymap[oy] & 31);
    overlay_rows = 0;
}

// ---- lists with samples: back to back (the kit's examples/samples) --------------------
// While a game's digital sound plays (a computer has the music), each list
// holds SCR_PCM_N samples, evenly spaced, with runs of the picture between
// them to fill the time, and is a little longer than a TV frame: the
// console goes from one straight into the next, so a list's length is the
// sample clock (about 5,930 a second). Such a list starts anywhere in the
// frame, so its blank part is empty and every video write is in its second
// part, at 31 cycles a byte; and the console may run it twice, which it
// survives (the bytes are what the console should hold). Registers aren't
// sent in these lists. After the last one, screen_list_quiet's short list
// puts the console back in step with the vertical blank.
#define PCM_RUN_T(n)    (106u + 31u * (n))
#define PCM_PSG_T(n)    (75u + 52u * (n))
#define PCM_END_T       54u             // the blank part's end
#define PCM_LIST_END_T  52u
#define PCM_LIST_T      SCR_PCM_LIST_T  // commands by gbkernel.asm's costs: over 59,277 + the sound bytes (307) + 100
#define PCM_PARK        7

static uint8_t *pcm_out;
static size_t pcm_len;
static uint32_t pcm_cost, pcm_refresh, pcm_block;

static void pcm_run(uint32_t a, uint32_t n, const uint8_t *src) {
    pcm_out[pcm_len++] = 1;
    pcm_out[pcm_len++] = (uint8_t)a;
    pcm_out[pcm_len++] = (uint8_t)(a >> 8 | 0x40);
    pcm_out[pcm_len++] = (uint8_t)n;
    memcpy(pcm_out + pcm_len, src + a, n);
    if (src != mirror.vram) memcpy(mirror.vram + a, src + a, n);   // the console has it once this list has run
    pcm_len += n;
    pcm_cost += PCM_RUN_T(n);
}

// the next byte the console doesn't have yet (the mirror's pending blocks), or -1
static int32_t pcm_next_diff(void) {
    for (int k = 0; k < 256; k++) {
        const uint32_t b = (pcm_block + (uint32_t)k) & 255;
        if (!(mirror.pending[b >> 5] >> (b & 31) & 1)) continue;
        const uint32_t a = b * 64;
        for (uint32_t i = 0; i < 64; i++)
            if (vdp.vram[a + i] != mirror.vram[a + i]) {
                pcm_block = b;
                return (int32_t)(a + i);
            }
        mirror.pending[b >> 5] &= ~(1u << (b & 31));
    }
    return -1;
}

// runs until `until`: the picture's changes, or else bytes the console has (sent again: they heal a misread one)
static SCR_HOT void pcm_fill(uint32_t until) {
    while (pcm_cost + PCM_RUN_T(1) <= until) {
        uint32_t n = (until - pcm_cost - PCM_RUN_T(0)) / 31;
        if (n > 255) n = 255;
        const int32_t d = pcm_next_diff();
        if (d >= 0) {
            if ((uint32_t)d + n > 0x4000) n = 0x4000 - (uint32_t)d;
            pcm_run((uint32_t)d, n, vdp.vram);
        } else {
            const uint32_t a = pcm_refresh;
            if (a + n > 0x4000) n = 0x4000 - a;
            pcm_run(a, n, mirror.vram);
            pcm_refresh = (a + n) & 0x3FFF;
        }
    }
}

size_t screen_list_pcm(const uint8_t *samples, int nb, uint8_t *list) {
    feed();
    place_pointer();
    uint32_t dirty[8] = {0};
    tms_take_dirty(&vdp, dirty);
    for (int i = 0; i < 8; i++) mirror.pending[i] |= dirty[i];
    pcm_out = list;
    pcm_len = 0;
    pcm_cost = 0;
    list[pcm_len++] = 0;                        // the blank part: empty
    pcm_cost += PCM_END_T;
    const uint32_t step = (PCM_LIST_T - PCM_END_T - PCM_PSG_T(nb + PCM_PARK) - PCM_LIST_END_T) / (SCR_PCM_N - 1);
    for (int k = 0; k < SCR_PCM_N; k++) {
        pcm_fill(PCM_END_T + (uint32_t)k * step);
        const int n = nb + (k == 0 ? PCM_PARK : 0);
        list[pcm_len++] = 2;
        list[pcm_len++] = (uint8_t)n;
        memcpy(list + pcm_len, samples + k * nb, (size_t)nb);
        pcm_len += (size_t)nb;
        if (k == 0) {
            // once a list: the tones parked at a period of 1, the noise off
            static const uint8_t park[PCM_PARK] = {0x81, 0x00, 0xA1, 0x00, 0xC1, 0x00, 0xFF};
            memcpy(list + pcm_len, park, PCM_PARK);
            pcm_len += PCM_PARK;
        }
        pcm_cost += PCM_PSG_T((uint32_t)n);
    }
    pcm_fill(PCM_LIST_T - PCM_LIST_END_T);
    list[pcm_len++] = 0;
    uint32_t left = 0;                          // what is still to go (feed() waits on it)
    for (uint32_t b = 0; b < 256; b++) {
        if (!(mirror.pending[b >> 5] >> (b & 31) & 1)) continue;
        for (uint32_t i = 0; i < 64; i++) left += vdp.vram[b * 64 + i] != mirror.vram[b * 64 + i];
    }
    mirror.backlog = left;
    return pcm_len;
}

size_t screen_list_quiet(const uint8_t *psg, int npsg, uint8_t *list) {
    size_t n = 0;
    list[n++] = 0;                              // the blank part: empty (this list starts where the last ended)
    list[n++] = 2;
    list[n++] = (uint8_t)npsg;
    memcpy(list + n, psg, (size_t)npsg);
    n += (size_t)npsg;
    list[n++] = 0;
    return n;
}
