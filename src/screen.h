// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// screen.h -- the game's 320 x 200 picture on the console (screen.c).
//
// The engine draws into a 320 x 200 picture of palette numbers. Each change
// is turned into the TMS9918's Graphics II bitmap: 240 x 192 in the middle
// of the console's 256 x 192 (the part a TV shows), the columns at 3/4
// (of each 4, the 1st and 4th kept, and the one of the middle two that
// differs from its neighbours), the lines as the layout says (all but 8),
// each palette colour as the nearest of the console's 15, and each run of
// 8 pixels along a line with its two best colours. Then a few rows of cells
// a TV frame go to lib/tms9918's mirror, which sends what changed, puts
// right what the console misread, and carries the pointer's two sprites.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCR_W 320
#define SCR_H 200
#define SCR_X0 8                // the picture's left edge on the console's 256
#define SCR_OUT_W 240

// Which source lines the console's 192 show
enum {
    SCR_LAYOUT_EVEN = 0,        // 1 line in 25 left out (SCI)
    SCR_LAYOUT_ROWS = 1,        // 8-line text rows, one of them left out (AGI): screen_drop_row()
};

void screen_init(void);
void screen_layout(int layout);
void screen_drop_row(int row);                  // SCR_LAYOUT_ROWS: the text row (0-24) left out
void screen_palette(const uint8_t *rgb, int start, int n);   // RGB triples, palette numbers start.. start + n - 1
void screen_dirty(int y0, int y1);              // source lines y0 to y1 - 1 changed
void screen_convert(const uint8_t *fb);         // the changed lines into the console's bitmap
bool screen_busy(void);                         // cells still to send
// the pointer: its pixels (w x h palette numbers, key = see-through), and
// where it is in the 320 x 200 picture
void screen_cursor(const uint8_t *px, int w, int h, int hot_x, int hot_y, uint8_t key);
void screen_pointer(int x, int y, bool shown);
// The next TV frame's list: the sound bytes, then what the console needs
// next of the picture. Offer it until cvf_publish() takes it.
size_t screen_list(const uint8_t *psg, int npsg, uint8_t *list);
// The whole console screen as one message (before the game, a menu): a
// 256 x 192 picture of console colours 1-15
void screen_canvas(const uint8_t *tms256x192);
// a source x, y in 320 x 200 as the console's pixel (for the pointer)
int screen_x(int x);
int screen_y(int y);
// the console pixel's source x, y (the other way)
int screen_src_x(int sx);
int screen_src_y(int sy);
uint32_t screen_backlog(void);
// Text in the console's cells (32 x 24, the font's capitals): messages
// before the game (screen_text_mode(true): the game's picture held back),
// and the overlay over a few rows while the game runs (the letter picker)
void screen_text_mode(bool on);
void screen_cls(uint8_t bg);
void screen_print(int col, int row, const char *s, uint8_t fg, uint8_t bg);
void screen_overlay(int row, const char *s, int sel0, int sel1, uint8_t fg, uint8_t bg, uint8_t sfg, uint8_t sbg);
void screen_overlay_off(void);                  // the game's picture there again (at the next screen_convert)

// The 1:1 view: 256 x 192 of the 320 x 200 picture, from column x and line
// y, unscaled (SCI's small text); off: the whole picture, 3/4 wide
void screen_view(bool on, int x, int y);
bool screen_view_on(void);
int screen_view_x(void);
int screen_view_y(void);

// A list with samples, back to back (screen.c): SCR_PCM_N samples of nb
// PSG bytes each; then, once they stop, screen_list_quiet's short list
#define SCR_PCM_N 100
#define SCR_PCM_LIST_T 59760u           // a list's commands (cycles)
#define SCR_PCM_PERIOD_T (SCR_PCM_LIST_T + 354u + 105u)   // and the kernel's own: about 5,940 samples a second
size_t screen_list_pcm(const uint8_t *samples, int nb, uint8_t *list);
size_t screen_list_quiet(const uint8_t *psg, int npsg, uint8_t *list);

#ifdef __cplusplus
}
#endif
