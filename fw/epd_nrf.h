#ifndef EPD_NRF_H
#define EPD_NRF_H

#include <stdint.h>
#include <stddef.h>

#define UI_W      296
#define UI_H      128
#define SCR_W     128
#define SCR_H     296
#define FB_BYTES  4736

#define BLACK     0
#define WHITE     1
#define RED       2

extern uint8_t fb_bw[FB_BYTES];
extern uint8_t fb_rr[FB_BYTES];

void epd_hw_init(void);
void epd_idle_hook(void);
void epd_refresh_bwr(void);
void epd_refresh_fast(void);

void fb_clear(int color);
void select_font(int id);
void draw_pixel(int x, int y, int color);
void draw_hline(int y, int x1, int x2, int color);
void draw_vline(int x, int y1, int y2, int color);
void draw_rect(int x1, int y1, int x2, int y2, int color);
void draw_box(int x1, int y1, int x2, int y2, int color);
void draw_round_rect(int x1, int y1, int x2, int y2, int color);
void draw_round_box(int x1, int y1, int x2, int y2, int color);
void draw_line(int x0, int y0, int x1, int y1, int color);
void draw_circle(int cx, int cy, int r, int color);
int  text_width(const char *str);
void draw_text(int x, int y, const char *str, int color);
int  draw_text_wrapped(int x, int y, int maxw, int line_h, int max_lines, const char *str, int color);
void draw_bitmap_mono(int x, int y, int w, int h, const uint8_t *data, int color);

#endif
