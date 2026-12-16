#include <stdint.h>
#include <stddef.h>
#include "../epd-clock-fw/src/epd/sfont.h"
#include "../epd-clock-fw/src/epd/font50.h"

#define GPIO_BASE   0x50000000UL
#define GPIO_OUTSET (*(volatile uint32_t *)(GPIO_BASE + 0x508))
#define GPIO_OUTCLR (*(volatile uint32_t *)(GPIO_BASE + 0x50C))
#define GPIO_IN     (*(volatile uint32_t *)(GPIO_BASE + 0x510))
#define GPIO_DIRSET (*(volatile uint32_t *)(GPIO_BASE + 0x518))
#define GPIO_PIN_CNF(n) (*(volatile uint32_t *)(GPIO_BASE + 0x700 + (n)*4))

#define PIN_BUSY  3
#define PIN_RST   4
#define PIN_DC    5
#define PIN_CS    6
#define PIN_PWR0  9
#define PIN_PWR1  10
#define PIN_LED_R 16
#define PIN_LED_G 17
#define PIN_LED_B 18
#define PIN_SCK   19
#define PIN_MOSI  20

#define UI_W 296
#define UI_H 128
#define SCR_W 128
#define SCR_H 296
#define FB_BYTES 4736

static uint8_t fb_bw[FB_BYTES];
static uint8_t fb_rr[FB_BYTES];
static const uint8_t *cur_font = sfont;

static void delay_ms(uint32_t ms) {
    for (volatile uint32_t i = 0; i < ms * 10000; i++) __asm volatile("nop");
}

static void spi_write(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if (b & (1 << i)) GPIO_OUTSET = (1 << PIN_MOSI);
        else              GPIO_OUTCLR = (1 << PIN_MOSI);
        GPIO_OUTSET = (1 << PIN_SCK);
        __asm volatile("nop; nop; nop; nop;");
        GPIO_OUTCLR = (1 << PIN_SCK);
        __asm volatile("nop; nop; nop; nop;");
    }
}

static void epd_cmd(uint8_t c) {
    GPIO_OUTCLR = (1 << PIN_DC);
    GPIO_OUTCLR = (1 << PIN_CS);
    spi_write(c);
    GPIO_OUTSET = (1 << PIN_CS);
}

static void epd_data(uint8_t d) {
    GPIO_OUTSET = (1 << PIN_DC);
    GPIO_OUTCLR = (1 << PIN_CS);
    spi_write(d);
    GPIO_OUTSET = (1 << PIN_CS);
}

static void epd_wait(void) {
    delay_ms(5);
    for (uint32_t t = 0; t < 25000; t++) {
        if (!(GPIO_IN & (1 << PIN_BUSY))) break;
        delay_ms(1);
    }
}

static void draw_pixel(int x, int y, int color) {
    // ROTATE_3 (270 deg) for 296x128 landscape on 128x296 panel
    int nx = y;
    int ny = SCR_H - 1 - x;
    if (nx < 0 || ny < 0 || nx >= SCR_W || ny >= SCR_H) return;
    int pos = ny * 16 + (nx >> 3);
    uint8_t mask = 0x80 >> (nx & 7);
    if (color == 1) { // WHITE
        fb_bw[pos] |= mask;
        fb_rr[pos] &= ~mask;
    } else if (color == 2) { // RED
        fb_bw[pos] |= mask;
        fb_rr[pos] |= mask;
    } else { // BLACK
        fb_bw[pos] &= ~mask;
        fb_rr[pos] &= ~mask;
    }
}

static void fill_rect(int x1, int y1, int x2, int y2, int color) {
    for (int y = y1; y <= y2; y++)
        for (int x = x1; x <= x2; x++)
            draw_pixel(x, y, color);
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

static void draw_text(int x, int y, const char *str, int color) {
    int u;
    while ((u = utf8_next(&str)) != 0) {
        const uint8_t *g = find_glyph(cur_font, u);
        if (!g) { x += 4; continue; }
        int adv = g[0], bw = g[1], bh = g[2], bx = (int8_t)g[3], by = (int8_t)g[4];
        int ls = (bw + 7) >> 3;
        const uint8_t *bm = g + 5;
        for (int r = 0; r < bh; r++) {
            for (int c = 0; c < bw; c++) {
                if (bm[r * ls + (c >> 3)] & (0x80 >> (c & 7)))
                    draw_pixel(x + bx + c, y + by + r, color);
            }
        }
        x += adv;
    }
}

int main(void) {
    delay_ms(1200);
    GPIO_DIRSET = (1 << 7) | (1 << PIN_LED_R) | (1 << PIN_LED_G) | (1 << PIN_LED_B) |
                  (1 << PIN_CS) | (1 << PIN_DC) | (1 << PIN_RST) |
                  (1 << PIN_SCK) | (1 << PIN_MOSI);
    GPIO_PIN_CNF(PIN_BUSY) = 0x00000000;
    GPIO_OUTSET = (1 << 7) | (1 << PIN_LED_R) | (1 << PIN_LED_G) | (1 << PIN_LED_B) |
                  (1 << PIN_CS) | (1 << PIN_RST);
    GPIO_OUTCLR = (1 << PIN_SCK);
    delay_ms(50);

    // Clear framebuffer to WHITE
    for (int i = 0; i < FB_BYTES; i++) { fb_bw[i] = 0xFF; fb_rr[i] = 0x00; }

    // Draw 2.9" 3-color clock preview
    fill_rect(0, 0, UI_W - 1, 20, 2); // Red header
    cur_font = sfont;
    draw_text(8, 2, "SoluM 2.9\" BWR · nRF52811", 1); // White on red

    cur_font = F_DSEG7_50;
    draw_text(58, 34, "18:05", 0); // Big black clock

    fill_rect(12, 98, UI_W - 13, 99, 2); // Red divider line
    cur_font = sfont;
    draw_text(14, 105, "Thứ 4, 16/12/2026 · 32°C · 3.0V", 0);

    // Send to EPD (exact SSD1619A sequence)
    GPIO_OUTCLR = (1 << PIN_RST); delay_ms(20);
    GPIO_OUTSET = (1 << PIN_RST); delay_ms(20);
    epd_wait();
    epd_cmd(0x12);
    epd_wait();

    epd_cmd(0x74); epd_data(0x54);
    epd_cmd(0x7E); epd_data(0x3B);
    epd_cmd(0x2B); epd_data(0x04); epd_data(0x63);
    epd_cmd(0x0C); epd_data(0x8B); epd_data(0x9C); epd_data(0x96); epd_data(0x0F);

    epd_cmd(0x01); epd_data(0x27); epd_data(0x01); epd_data(0x00);
    epd_cmd(0x11); epd_data(0x03);
    epd_cmd(0x44); epd_data(0x00); epd_data(0x0F);
    epd_cmd(0x45); epd_data(0x00); epd_data(0x00); epd_data(0x27); epd_data(0x01);
    epd_cmd(0x3C); epd_data(0x05);
    epd_cmd(0x18); epd_data(0x80);

    epd_cmd(0x22); epd_data(0xB1);
    epd_cmd(0x20);
    epd_wait();

    epd_cmd(0x03); epd_data(0x17);
    epd_cmd(0x04); epd_data(0x41); epd_data(0xAC); epd_data(0x32);
    epd_cmd(0x2C); epd_data(0x38);

    epd_cmd(0x4E); epd_data(0x00);
    epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
    epd_cmd(0x24);
    for (int i = 0; i < FB_BYTES; i++) epd_data(fb_bw[i]);

    epd_cmd(0x4E); epd_data(0x00);
    epd_cmd(0x4F); epd_data(0x00); epd_data(0x00);
    epd_cmd(0x26);
    for (int i = 0; i < FB_BYTES; i++) epd_data(fb_rr[i]);

    epd_cmd(0x22); epd_data(0xC7);
    epd_cmd(0x20);
    epd_wait();
    epd_cmd(0x10); epd_data(0x01);
    GPIO_OUTCLR = (1 << 7);

    while (1) {
        GPIO_OUTCLR = (1 << PIN_LED_G); delay_ms(150);
        GPIO_OUTSET = (1 << PIN_LED_G); delay_ms(850);
    }
}

void Reset_Handler(void) { main(); }
__attribute__((section(".isr_vector")))
const uint32_t vectors[] = { 0x20006000UL, (uint32_t)Reset_Handler };
