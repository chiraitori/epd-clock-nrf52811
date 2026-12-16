#include "epd_nrf.h"
#include "nrf.h"
#include "fonts/sfont.h"
#include "fonts/sfontm.h"
#include "fonts/sfontd.h"
#include "fonts/font50.h"

#define PIN_BUSY  3
#define PIN_RST   4
#define PIN_DC    5
#define PIN_CS    6
#define PIN_PWR   7
#define PIN_SCK   19
#define PIN_MOSI  20

uint8_t fb_bw[FB_BYTES];
uint8_t fb_rr[FB_BYTES];

static const uint8_t *const font_list[6] = {
    sfont, F_DSEG7_50, sfont, F_DSEG7_50, sfontm, sfontd
};
static const uint8_t *current_font = sfont;
static uint8_t epd_first_clear = 1;

#define PARTIAL_XB0   3    /* y = 24..79 (7 bytes = 56px vertical) */
#define PARTIAL_XB_N  7
#define PARTIAL_NY0   16   /* x = 16..279 (264px horizontal) */
#define PARTIAL_NY_N  264

static uint8_t prev_bw_win[PARTIAL_NY_N * PARTIAL_XB_N];
static uint8_t prev_bw_valid = 0;

static void save_prev_bw_win(void) {
    for (int ny = 0; ny < PARTIAL_NY_N; ny++) {
        int pos = (PARTIAL_NY0 + ny) * 16 + PARTIAL_XB0;
        for (int xb = 0; xb < PARTIAL_XB_N; xb++) {
            prev_bw_win[ny * PARTIAL_XB_N + xb] = fb_bw[pos + xb];
        }
    }
    prev_bw_valid = 1;
}

static void delay_ms(uint32_t ms) {
    for (volatile uint32_t i = 0; i < ms * 10000; i++) __asm volatile("nop");
}

static inline void spi_write(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if (b & (1 << i)) NRF_P0->OUTSET = (1 << PIN_MOSI);
        else              NRF_P0->OUTCLR = (1 << PIN_MOSI);
        NRF_P0->OUTSET = (1 << PIN_SCK);
        __asm volatile("nop; nop; nop; nop;");
        NRF_P0->OUTCLR = (1 << PIN_SCK);
        __asm volatile("nop; nop; nop; nop;");
    }
}

static void epd_cmd(uint8_t c) {
    NRF_P0->OUTCLR = (1 << PIN_DC);
    NRF_P0->OUTCLR = (1 << PIN_CS);
    spi_write(c);
    NRF_P0->OUTSET = (1 << PIN_CS);
}

static void epd_data(uint8_t d) {
    NRF_P0->OUTSET = (1 << PIN_DC);
    NRF_P0->OUTCLR = (1 << PIN_CS);
    spi_write(d);
    NRF_P0->OUTSET = (1 << PIN_CS);
}

__attribute__((weak)) void epd_idle_hook(void) {}

static void epd_wait(void) {
    delay_ms(5);
    for (uint32_t t = 0; t < 5000; t++) {
        if (!(NRF_P0->IN & (1 << PIN_BUSY))) break;
        epd_idle_hook();
        delay_ms(5);
    }
}

void epd_hw_init(void) {
    NRF_P0->DIRSET = (1 << PIN_PWR) | (1 << PIN_CS) | (1 << PIN_DC) |
                     (1 << PIN_RST) | (1 << PIN_SCK) | (1 << PIN_MOSI);
    NRF_P0->PIN_CNF[PIN_BUSY] = 0x00000000;
    NRF_P0->OUTCLR = (1 << PIN_PWR) | (1 << PIN_SCK);
    NRF_P0->OUTSET = (1 << PIN_CS) | (1 << PIN_RST);
}

void epd_refresh_bwr(void) {
    NRF_P0->OUTSET = (1 << PIN_PWR) | (1 << PIN_CS) | (1 << PIN_RST);
    NRF_P0->OUTCLR = (1 << PIN_SCK);
    delay_ms(30);

    NRF_P0->OUTCLR = (1 << PIN_RST); delay_ms(20);
    NRF_P0->OUTSET = (1 << PIN_RST); delay_ms(20);
    epd_wait();

    epd_cmd(0x12);
    epd_wait();

    epd_cmd(0x74); epd_data(0x54);
    epd_cmd(0x7E); epd_data(0x3B);
    epd_cmd(0x2B); epd_data(0x04); epd_data(0x63);
    epd_cmd(0x0C); epd_data(0x8B); epd_data(0x9C); epd_data(0x96); epd_data(0x0F);

    if (epd_first_clear) {
        // Clear full 168x384 controller RAM once to remove bezel-edge noise
        epd_first_clear = 0;
        epd_cmd(0x01); epd_data(0x7F); epd_data(0x01); epd_data(0x00);
        epd_cmd(0x11); epd_data(0x03);
        epd_cmd(0x44); epd_data(0x00); epd_data(0x14);
        epd_cmd(0x45); epd_data(0x00); epd_data(0x00); epd_data(0x7F); epd_data(0x01);
        epd_cmd(0x4E); epd_data(0x00);
        epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
        epd_cmd(0x24);
        for (int i = 0; i < 21 * 384; i++) epd_data(0xFF);
        epd_cmd(0x4E); epd_data(0x00);
        epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
        epd_cmd(0x26);
        for (int i = 0; i < 21 * 384; i++) epd_data(0x00);
    }

    epd_cmd(0x01); epd_data(0x27); epd_data(0x01); epd_data(0x00);
    epd_cmd(0x11); epd_data(0x03);
    // 8px X-offset (0x01..0x10 = 128px) aligns visible glass on SoluM EL029H2WRL
    epd_cmd(0x44); epd_data(0x01); epd_data(0x10);
    epd_cmd(0x45); epd_data(0x00); epd_data(0x00); epd_data(0x27); epd_data(0x01);
    epd_cmd(0x3C); epd_data(0x05);
    epd_cmd(0x18); epd_data(0x80);

    epd_cmd(0x22); epd_data(0xB1);
    epd_cmd(0x20);
    epd_wait();

    epd_cmd(0x03); epd_data(0x17);
    epd_cmd(0x04); epd_data(0x41); epd_data(0xAC); epd_data(0x32);
    epd_cmd(0x2C); epd_data(0x38);

    epd_cmd(0x4E); epd_data(0x01);
    epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
    epd_cmd(0x24);
    for (int i = 0; i < FB_BYTES; i++) epd_data(fb_bw[i]);

    epd_cmd(0x4E); epd_data(0x01);
    epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
    epd_cmd(0x26);
    for (int i = 0; i < FB_BYTES; i++) epd_data(fb_rr[i]);

    epd_cmd(0x22); epd_data(0xC7);
    epd_cmd(0x20);
    epd_wait();

    save_prev_bw_win();

    epd_cmd(0x10); epd_data(0x01);
    delay_ms(5);
    NRF_P0->OUTCLR = (1 << PIN_PWR);
}

/*
 * 159-byte SSD1680-family differential partial LUT (WF_PARTIAL_2IN9).
 * Group0 drives changed pixels (B<->W); Group1 applies a gentle 2-frame
 * contrast touch-up (LUT0 +VSH, LUT3 -VSL) across the full frame so static
 * black text and white background stay crisp instead of drifting gray.
 */
static const uint8_t wf_partial_159[159] = {
    0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* LUT0: B->B (+VSH 2f) */
    0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* LUT1: B->W (-VSL) */
    0x40, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* LUT2: W->B (+VSH) */
    0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* LUT3: W->W (-VSL 2f) */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* LUT4: VCOM DC */
    0x0E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02,                               /* Group0: 28 frames */
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group1: 1 frame touch-up */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group2 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group3 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group4 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group5 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group6 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group7 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group8 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group9 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group10 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                               /* Group11 */
    0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x00, 0x00, 0x00,                   /* FR[6], XON[3] */
    0x22, 0x17, 0x41, 0xAC, 0x32, 0x38,                                     /* EOPT, VGH, VSH1/2/VSL, VCOM */
};

void epd_refresh_fast(void) {
    if (!prev_bw_valid) {
        epd_refresh_bwr();
        return;
    }

    NRF_P0->OUTSET = (1 << PIN_PWR) | (1 << PIN_CS) | (1 << PIN_RST);
    NRF_P0->OUTCLR = (1 << PIN_SCK);
    delay_ms(30);

    NRF_P0->OUTCLR = (1 << PIN_RST); delay_ms(20);
    NRF_P0->OUTSET = (1 << PIN_RST); delay_ms(20);
    epd_wait();

    epd_cmd(0x12);
    epd_wait();

    epd_cmd(0x74); epd_data(0x54);
    epd_cmd(0x7E); epd_data(0x3B);
    epd_cmd(0x2B); epd_data(0x04); epd_data(0x63);
    epd_cmd(0x0C); epd_data(0x8B); epd_data(0x9C); epd_data(0x96); epd_data(0x0F);

    epd_cmd(0x01); epd_data(0x27); epd_data(0x01); epd_data(0x00);
    epd_cmd(0x11); epd_data(0x03);
    epd_cmd(0x44); epd_data(0x01); epd_data(0x10);
    epd_cmd(0x45); epd_data(0x00); epd_data(0x00); epd_data(0x27); epd_data(0x01);
    epd_cmd(0x3C); epd_data(0x80);

    epd_cmd(0x32);
    for (int i = 0; i < 153; i++) epd_data(wf_partial_159[i]);
    epd_wait();
    epd_cmd(0x3F); epd_data(wf_partial_159[153]);
    epd_cmd(0x03); epd_data(wf_partial_159[154]);
    epd_cmd(0x04); epd_data(wf_partial_159[155]); epd_data(wf_partial_159[156]); epd_data(wf_partial_159[157]);
    epd_cmd(0x2C); epd_data(wf_partial_159[158]);

    epd_cmd(0x37);
    epd_data(0x00); epd_data(0x00); epd_data(0x00); epd_data(0x00); epd_data(0x00);
    epd_data(0x40); epd_data(0x00); epd_data(0x00); epd_data(0x00); epd_data(0x00);

    epd_cmd(0x4E); epd_data(0x01);
    epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
    epd_cmd(0x24);
    for (int ny = 0; ny < SCR_H; ny++) {
        for (int xb = 0; xb < 16; xb++) {
            int pos = ny * 16 + xb;
            if (ny >= PARTIAL_NY0 && ny < PARTIAL_NY0 + PARTIAL_NY_N &&
                xb >= PARTIAL_XB0 && xb < PARTIAL_XB0 + PARTIAL_XB_N) {
                uint8_t red_m = fb_rr[pos];
                uint8_t old_b = prev_bw_win[(ny - PARTIAL_NY0) * PARTIAL_XB_N + (xb - PARTIAL_XB0)];
                /* Map red pixels to (0,0) = LUT0 (+VSH 1f) instead of LUT3 (-VSL) */
                epd_data((fb_bw[pos] & (uint8_t)~red_m) | (old_b & red_m));
            } else {
                epd_data(fb_bw[pos] & (uint8_t)~fb_rr[pos]);
            }
        }
    }

    epd_cmd(0x4E); epd_data(0x01);
    epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
    epd_cmd(0x26);
    for (int ny = 0; ny < SCR_H; ny++) {
        for (int xb = 0; xb < 16; xb++) {
            int pos = ny * 16 + xb;
            if (ny >= PARTIAL_NY0 && ny < PARTIAL_NY0 + PARTIAL_NY_N &&
                xb >= PARTIAL_XB0 && xb < PARTIAL_XB0 + PARTIAL_XB_N) {
                uint8_t red_m = fb_rr[pos];
                uint8_t old_b = prev_bw_win[(ny - PARTIAL_NY0) * PARTIAL_XB_N + (xb - PARTIAL_XB0)];
                epd_data(old_b & (uint8_t)~red_m);
            } else {
                epd_data(fb_bw[pos] & (uint8_t)~fb_rr[pos]);
            }
        }
    }

    epd_cmd(0x22); epd_data(0xC7);
    epd_cmd(0x20);
    epd_wait();

    for (int ny = 0; ny < PARTIAL_NY_N; ny++) {
        int pos = (PARTIAL_NY0 + ny) * 16 + PARTIAL_XB0;
        for (int xb = 0; xb < PARTIAL_XB_N; xb++) {
            uint8_t red_m = fb_rr[pos + xb];
            uint8_t old_b = prev_bw_win[ny * PARTIAL_XB_N + xb];
            prev_bw_win[ny * PARTIAL_XB_N + xb] = (fb_bw[pos + xb] & (uint8_t)~red_m) | (old_b & red_m);
        }
    }

    epd_cmd(0x10); epd_data(0x01);
    delay_ms(5);
    NRF_P0->OUTCLR = (1 << PIN_PWR);
}

void fb_clear(int color) {
    uint8_t bw = (color == BLACK) ? 0x00 : 0xFF;
    uint8_t rr = (color == RED) ? 0xFF : 0x00;
    for (int i = 0; i < FB_BYTES; i++) {
        fb_bw[i] = bw;
        fb_rr[i] = rr;
    }
}

void select_font(int id) {
    if (id < 0 || id >= 6) id = 0;
    current_font = font_list[id];
}

void draw_pixel(int x, int y, int color) {
    int nx = y;
    int ny = SCR_H - 1 - x;
    if (nx < 0 || ny < 0 || nx >= SCR_W || ny >= SCR_H) return;
    int pos = ny * 16 + (nx >> 3);
    uint8_t mask = (uint8_t)(0x80 >> (nx & 7));
    if (color == WHITE) {
        fb_bw[pos] |= mask;
        fb_rr[pos] &= ~mask;
    } else if (color == RED) {
        fb_bw[pos] |= mask;
        fb_rr[pos] |= mask;
    } else {
        fb_bw[pos] &= ~mask;
        fb_rr[pos] &= ~mask;
    }
}

void draw_hline(int y, int x1, int x2, int color) {
    if (x1 > x2) { int t = x1; x1 = x2; x2 = t; }
    for (int x = x1; x <= x2; x++) draw_pixel(x, y, color);
}

void draw_vline(int x, int y1, int y2, int color) {
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; }
    for (int y = y1; y <= y2; y++) draw_pixel(x, y, color);
}

void draw_rect(int x1, int y1, int x2, int y2, int color) {
    draw_hline(y1, x1, x2, color);
    draw_hline(y2, x1, x2, color);
    draw_vline(x1, y1, y2, color);
    draw_vline(x2, y1, y2, color);
}

void draw_box(int x1, int y1, int x2, int y2, int color) {
    if (x1 > x2) { int t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; }
    for (int y = y1; y <= y2; y++)
        for (int x = x1; x <= x2; x++)
            draw_pixel(x, y, color);
}

void draw_round_rect(int x1, int y1, int x2, int y2, int color) {
    draw_hline(y1, x1 + 1, x2 - 1, color);
    draw_hline(y2, x1 + 1, x2 - 1, color);
    draw_vline(x1, y1 + 1, y2 - 1, color);
    draw_vline(x2, y1 + 1, y2 - 1, color);
}

void draw_round_box(int x1, int y1, int x2, int y2, int color) {
    draw_hline(y1, x1 + 1, x2 - 1, color);
    draw_box(x1, y1 + 1, x2, y2 - 1, color);
    draw_hline(y2, x1 + 1, x2 - 1, color);
}

void draw_line(int x0, int y0, int x1, int y1, int color) {
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        draw_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void draw_circle(int cx, int cy, int r, int color) {
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        draw_pixel(cx + x, cy + y, color); draw_pixel(cx + y, cy + x, color);
        draw_pixel(cx - y, cy + x, color); draw_pixel(cx - x, cy + y, color);
        draw_pixel(cx - x, cy - y, color); draw_pixel(cx - y, cy - x, color);
        draw_pixel(cx + y, cy - x, color); draw_pixel(cx + x, cy - y, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
}

static const uint8_t *find_glyph(const uint8_t *font, int ucs) {
    int lo = 0, hi = (font[0] | (font[1] << 8)) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        int cu = font[2 + mid * 4] | (font[3 + mid * 4] << 8);
        if (cu == ucs) {
            int off = font[4 + mid * 4] | (font[5 + mid * 4] << 8);
            return font + off;
        }
        if (cu < ucs) lo = mid + 1; else hi = mid - 1;
    }
    return NULL;
}

static int utf8_next(const char **p) {
    const uint8_t *s = (const uint8_t *)*p;
    if (!*s) return 0;
    if (*s < 0x80) { (*p)++; return *s; }
    if (*s < 0xE0) { int u = ((s[0]&0x1F)<<6)|(s[1]&0x3F); (*p)+=2; return u; }
    int u = ((s[0]&0x0F)<<12)|((s[1]&0x3F)<<6)|(s[2]&0x3F); (*p)+=3; return u;
}

int text_width(const char *str) {
    int w = 0, u;
    while ((u = utf8_next(&str)) != 0) {
        const uint8_t *g = find_glyph(current_font, u);
        w += g ? g[0] : 4;
    }
    return w;
}

void draw_text(int x, int y, const char *str, int color) {
    int u;
    while ((u = utf8_next(&str)) != 0) {
        const uint8_t *g = find_glyph(current_font, u);
        if (!g) { x += 4; continue; }
        int adv = g[0], bw = g[1], bh = g[2], bx = (int8_t)g[3], by = (int8_t)g[4];
        int ls = (bw + 7) >> 3;
        const uint8_t *bm = g + 5;
        for (int r = 0; r < bh; r++)
            for (int c = 0; c < bw; c++)
                if (bm[r * ls + (c >> 3)] & (0x80 >> (c & 7)))
                    draw_pixel(x + bx + c, y + by + r, color);
        x += adv;
    }
}

int draw_text_wrapped(int x, int y, int maxw, int line_h, int max_lines, const char *str, int color) {
    int lines = 0;
    char buf[96];
    while (*str && lines < max_lines) {
        int len = 0, last_sp = -1, w = 0;
        const char *p = str;
        while (*p && len < (int)sizeof(buf) - 4) {
            if (*p == '\n') { p++; break; }
            const char *prev = p;
            int u = utf8_next(&p);
            const uint8_t *g = find_glyph(current_font, u);
            int cw = g ? g[0] : 4;
            if (w + cw > maxw && len > 0) {
                if (last_sp > 0) { len = last_sp; p = str + last_sp + 1; }
                else { p = prev; }
                break;
            }
            int clen = (int)(p - prev);
            for (int k = 0; k < clen; k++) buf[len++] = prev[k];
            if (u == ' ') last_sp = len - 1;
            w += cw;
        }
        buf[len] = 0;
        draw_text(x, y + lines * line_h, buf, color);
        lines++;
        str = p;
        while (*str == ' ') str++;
    }
    return lines;
}

void draw_bitmap_mono(int x, int y, int w, int h, const uint8_t *data, int color) {
    int ls = (w + 7) >> 3;
    for (int r = 0; r < h; r++)
        for (int c = 0; c < w; c++)
            if (data[r * ls + (c >> 3)] & (0x80 >> (c & 7)))
                draw_pixel(x + c, y + r, color);
}
