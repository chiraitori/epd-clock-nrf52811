#include "clock_ui.h"
#include "epd_nrf.h"
#include <stdio.h>
#include <string.h>

uint16_t g_year = 2025;
uint8_t  g_month = 0, g_date = 0, g_wday = 3;
uint8_t  g_hour = 0, g_minute = 0, g_second = 0;
uint8_t  g_lyear = 4, g_lmonth = 11, g_ldate = 1;
int32_t  g_cal_minute = -1;
uint8_t  g_h24_format = 1;
uint8_t  g_clock_face = 0;
int8_t   g_sleep_begin = -1, g_sleep_end = -1;
int8_t   g_temperature = 30;
uint16_t g_batt_mv = 3000;
uint8_t  g_batt_pct = 100;
uint8_t  g_ble_connected = 0;
uint8_t  g_has_custom_img = 0;
char     g_dev_name[24] = "DLG-CLOCK-0000";

char     g_ev_text[48] = "";
int32_t  g_ev_day = 0;
char     g_note_text[160] = "";
uint16_t g_timer_total = 0, g_timer_rem = 0;
uint8_t  g_timer_state = 0;
int16_t  g_tz2_offset_min = 120;
char     g_tz2_label[12] = "TOKYO";

static const char *const wday_vn[7] = {
    "Chủ nhật", "Thứ 2", "Thứ 3", "Thứ 4", "Thứ 5", "Thứ 6", "Thứ 7"
};
static const char *const wd_short[7] = { "CN", "T2", "T3", "T4", "T5", "T6", "T7" };
static const char *const can_str[10] = { "Giáp","Ất","Bính","Đinh","Mậu","Kỷ","Canh","Tân","Nhâm","Quý" };
static const char *const chi_str[12] = { "Tý","Sửu","Dần","Mão","Thìn","Tỵ","Ngọ","Mùi","Thân","Dậu","Tuất","Hợi" };
static const uint8_t month_days[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };

static const uint8_t bmp_horse_44x32[192] = {
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x80,0x00, 0x00,0x00,0x00,0x01,0xc0,0x00,
    0x00,0x00,0x00,0x03,0xe0,0x00, 0x00,0x00,0x00,0x07,0xf0,0x00,
    0x00,0x00,0x00,0x0f,0xf8,0x00, 0x00,0x00,0x00,0x1f,0xbc,0x00,
    0x00,0x00,0x00,0x3f,0xfc,0x00, 0x00,0x00,0x00,0x7f,0xfe,0x00,
    0x00,0x00,0x00,0xff,0xfc,0x00, 0x00,0x00,0x01,0xff,0xc0,0x00,
    0x00,0x00,0x03,0xff,0x80,0x00, 0x01,0xe0,0x0f,0xff,0x00,0x00,
    0x07,0xf0,0x7f,0xff,0x00,0x00, 0x0f,0xff,0xff,0xff,0x00,0x00,
    0x1f,0xff,0xff,0xfe,0x00,0x00, 0x3f,0xff,0xff,0xfe,0x00,0x00,
    0x7c,0xff,0xff,0xfc,0x00,0x00, 0x70,0xff,0xff,0xf8,0x00,0x00,
    0x60,0x7f,0xff,0xf0,0x00,0x00, 0x40,0x7f,0xff,0xe0,0x00,0x00,
    0x00,0x78,0x07,0xe0,0x00,0x00, 0x00,0x70,0x03,0xe0,0x00,0x00,
    0x00,0x70,0x01,0xe0,0x00,0x00, 0x00,0x60,0x00,0xe0,0x00,0x00,
    0x00,0x60,0x00,0xe0,0x00,0x00, 0x00,0x60,0x00,0x70,0x00,0x00,
    0x00,0x40,0x00,0x30,0x00,0x00, 0x00,0x40,0x00,0x30,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
};

static int get_month_days(int y, int m) {
    if (m == 1 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) return 29;
    return month_days[m];
}

int32_t day_serial(int y, int m, int d) {
    y -= (m <= 2);
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static int calc_wday(int y, int m1, int d1) {
    int32_t ds = day_serial(y, m1, d1);
    int w = (int)((ds + 4) % 7);
    return (w < 0) ? w + 7 : w;
}

void clock_reset_state(void) {
    g_year = 2025; g_month = 0; g_date = 0; g_wday = 3;
    g_hour = 0; g_minute = 0; g_second = 0;
    g_lyear = 4; g_lmonth = 11; g_ldate = 1;
    g_cal_minute = -1;
    g_h24_format = 1;
    g_clock_face = 0;
    g_sleep_begin = -1; g_sleep_end = -1;
    g_ev_text[0] = 0; g_ev_day = 0;
    g_note_text[0] = 0;
    g_timer_total = 0; g_timer_rem = 0; g_timer_state = 0;
    g_has_custom_img = 0;
    g_tz2_offset_min = 120;
    strcpy(g_tz2_label, "TOKYO");
}

void clock_set_from_pkt(const uint8_t *buf) {
    g_year   = (uint16_t)(buf[1] | (buf[2] << 8));
    g_month  = buf[3];
    g_date   = (buf[4] > 0) ? (buf[4] - 1) : 0;
    g_hour   = buf[5];
    g_minute = buf[6];
    g_second = buf[7];
    g_wday   = buf[8] % 7;
    g_lyear  = buf[9];
    g_lmonth = buf[10];
    g_ldate  = (buf[11] > 0) ? (buf[11] - 1) : 0;
    g_cal_minute = 0;
}

int clock_tick_1s(void) {
    g_second++;
    if (g_second < 60) return 0;
    g_second = 0;
    g_minute++;
    if (g_cal_minute >= 0) g_cal_minute++;
    if (g_timer_state == 1 && g_timer_rem > 0) {
        g_timer_rem--;
        if (g_timer_rem == 0) g_timer_state = 3;
    }
    if (g_minute >= 60) {
        g_minute = 0;
        g_hour++;
        if (g_hour >= 24) {
            g_hour = 0;
            g_wday = (g_wday + 1) % 7;
            g_date++;
            if (g_date >= get_month_days(g_year, g_month)) {
                g_date = 0;
                g_month++;
                if (g_month >= 12) { g_month = 0; g_year++; }
            }
            g_ldate++;
            if (g_ldate >= 30) { g_ldate = 0; g_lmonth = (g_lmonth + 1) % 12; }
        }
    }
    return 1;
}

static void fmt_clock_str(char *buf) {
    int h = g_hour;
    if (!g_h24_format) { h %= 12; if (h == 0) h = 12; }
    sprintf(buf, "%02d:%02d", h, g_minute);
}

static void fmt_volt(char *buf) {
    sprintf(buf, "%d.%02dV", g_batt_mv / 1000, (g_batt_mv % 1000) / 10);
}

static void draw_bt_icon(int x, int y, int color) {
    draw_vline(x + 3, y + 1, y + 11, color);
    draw_line(x + 3, y + 1, x + 6, y + 4, color);
    draw_line(x + 6, y + 4, x + 1, y + 8, color);
    draw_line(x + 1, y + 4, x + 6, y + 8, color);
    draw_line(x + 6, y + 8, x + 3, y + 11, color);
    if (!g_ble_connected) draw_line(x + 1, y + 2, x + 6, y + 10, RED);
}

static void draw_batt_icon(int x, int y) {
    draw_rect(x, y + 1, x + 16, y + 9, BLACK);
    draw_box(x + 17, y + 3, x + 18, y + 7, BLACK);
    int bars = (g_batt_pct >= 75) ? 4 : (g_batt_pct >= 50) ? 3 : (g_batt_pct >= 25) ? 2 : 1;
    int col = (bars == 1) ? RED : BLACK;
    for (int i = 0; i < bars; i++)
        draw_box(x + 2 + i * 3, y + 3, x + 4 + i * 3, y + 7, col);
}

static void draw_center(int x0, int w, int y, const char *s, int color) {
    int tw = text_width(s);
    int dx = x0 + (w - tw) / 2;
    draw_text(dx < 0 ? 0 : dx, y, s, color);
}

static void draw_header(const char *title, const char *right_txt, int bg_color) {
    draw_box(0, 2, UI_W - 1, 21, bg_color);
    select_font(0);
    draw_text(6, 4, title, WHITE);
    if (right_txt && right_txt[0]) {
        int tw = text_width(right_txt);
        draw_text(UI_W - 6 - tw, 4, right_txt, WHITE);
    }
}

static void draw_month_grid(int x0, int cell, int y0, int rh, int font_id) {
    char tbuf[8];
    int first_w = calc_wday(g_year, g_month + 1, 1);
    int mdays = get_month_days(g_year, g_month);
    select_font(font_id);
    for (int d = 1; d <= mdays; d++) {
        int slot = first_w + d - 1;
        int r = slot / 7, c = slot % 7;
        int y = y0 + r * rh;
        sprintf(tbuf, "%d", d);
        if (d == g_date + 1) {
            draw_round_box(x0 + c * cell + 2, y, x0 + (c + 1) * cell - 3, y + rh - 2, RED);
            draw_center(x0 + c * cell, cell, y + 1, tbuf, WHITE);
        } else {
            draw_center(x0 + c * cell, cell, y + 1, tbuf, (c == 0) ? RED : BLACK);
        }
    }
}

static void face_setup(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    sprintf(tbuf, "%s · %d°C", vbuf, g_temperature);
    draw_header("SETUP ĐỒNG HỒ", tbuf, RED);
    draw_round_rect(4, 25, UI_W - 5, UI_H - 5, BLACK);
    select_font(0);
    draw_text(10, 31, "1. Mở app EPD Clock M3", BLACK);
    sprintf(tbuf, "2. Kết nối: %s", g_dev_name);
    draw_text(10, 49, tbuf, RED);
    draw_text(10, 67, "3. Đồng bộ giờ (15 mặt 3 màu)", BLACK);
    draw_hline(87, 10, UI_W - 11, BLACK);
    draw_text(10, 94, "Nút 1: Đổi mặt · Nút 2: Làm mới", BLACK);
    draw_bt_icon(UI_W - 22, 94, BLACK);
}

static void face_big_clock(int style) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    select_font(0);
    sprintf(tbuf, "%s, %02d/%02d/%04d", wday_vn[g_wday], g_date + 1, g_month + 1, g_year);
    if (style == 1) {
        draw_header(tbuf, "", RED);
        fmt_volt(vbuf);
        draw_text(UI_W - 30 - text_width(vbuf), 5, vbuf, WHITE);
        draw_batt_icon(UI_W - 24, 6);
    } else {
        draw_text(6, 6, tbuf, (g_wday == 0) ? RED : BLACK);
        fmt_volt(vbuf);
        draw_text(UI_W - 28 - text_width(vbuf), 6, vbuf, BLACK);
        draw_batt_icon(UI_W - 22, 7);
        draw_hline(23, 6, UI_W - 7, RED);
    }

    select_font(1);
    fmt_clock_str(tbuf);
    draw_center(0, UI_W, 28, tbuf, BLACK);
    if (!g_h24_format) {
        draw_round_box(UI_W - 34, 46, UI_W - 8, 63, RED);
        select_font(0);
        draw_center(UI_W - 34, 26, 47, (g_hour >= 12) ? "CH" : "SA", WHITE);
    }

    draw_hline(88, 6, UI_W - 7, BLACK);
    draw_round_box(6, 95, 31, 114, RED);
    select_font(0);
    draw_center(6, 25, 97, "ÂM", WHITE);
    sprintf(tbuf, "%d/%d · %s %s · %d°C",
            g_ldate + 1, (g_lmonth & 0x7F) + 1,
            can_str[(g_lyear + 6) % 10], chi_str[(g_lyear + 8) % 12],
            g_temperature);
    draw_text(37, 97, tbuf, BLACK);
    draw_bt_icon(UI_W - 18, 97, BLACK);
}

static void face_picture_empty(void) {
    char tbuf[32];
    fb_clear(WHITE);
    sprintf(tbuf, "%02d:%02d", g_hour, g_minute);
    draw_header("ẢNH TÙY CHỈNH", tbuf, RED);
    draw_round_rect(8, 28, UI_W - 9, UI_H - 8, BLACK);
    select_font(0);
    draw_center(8, UI_W - 16, 46, "Chưa có ảnh nào được nạp", RED);
    draw_center(8, UI_W - 16, 68, "Mở tab Ảnh trên app EPD Clock M3", BLACK);
    draw_center(8, UI_W - 16, 88, "để gửi ảnh 296×128 (Đen / Trắng / Đỏ)", BLACK);
}

static void face_month_calendar(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    sprintf(tbuf, "THÁNG %d / %d", g_month + 1, g_year);
    draw_header(tbuf, vbuf, RED);

    int cell = (UI_W - 16) / 7;
    int x0 = (UI_W - cell * 7) / 2;
    select_font(0);
    for (int i = 0; i < 7; i++)
        draw_center(x0 + i * cell, cell, 24, wd_short[i], (i == 0) ? RED : BLACK);
    draw_hline(40, x0, x0 + cell * 7 - 1, BLACK);

    int first_w = calc_wday(g_year, g_month + 1, 1);
    int mdays = get_month_days(g_year, g_month);
    int rows = (first_w + mdays + 6) / 7;
    int rh = (rows <= 5) ? 16 : 13;
    draw_month_grid(x0, cell, 42, rh, 5);
}

static void face_event_countdown(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    sprintf(tbuf, "%02d:%02d · %s", g_hour, g_minute, vbuf);
    draw_header("ĐẾM NGƯỢC SỰ KIỆN", tbuf, RED);

    draw_round_rect(6, 27, UI_W - 7, 74, BLACK);
    select_font(0);
    draw_text_wrapped(12, 33, UI_W - 26, 16, 2,
                      g_ev_text[0] ? g_ev_text : "Chưa đặt sự kiện từ app", BLACK);

    if (g_ev_day > 0) {
        int32_t today = day_serial(g_year, g_month + 1, g_date + 1);
        int32_t diff = g_ev_day - today;
        select_font(4);
        sprintf(tbuf, "%ld", (long)(diff >= 0 ? diff : -diff));
        draw_text(12, 81, tbuf, RED);
        select_font(0);
        draw_text(12 + text_width(tbuf) + 6, 85, diff >= 0 ? "ngày nữa" : "ngày trước", BLACK);
    } else {
        draw_text(12, 85, "Mở app để đặt ngày đếm ngược", BLACK);
    }
    if (g_note_text[0]) {
        draw_hline(104, 6, UI_W - 7, BLACK);
        draw_text_wrapped(6, 108, UI_W - 12, 15, 1, g_note_text, BLACK);
    }
}

static void face_tearoff_card(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    select_font(0);
    draw_text(6, 6, vbuf, BLACK);
    sprintf(tbuf, "%d°C", g_temperature);
    draw_text(52, 6, tbuf, BLACK);
    draw_bt_icon(92, 6, BLACK);
    draw_hline(23, 6, 194, BLACK);

    select_font(4);
    fmt_clock_str(tbuf);
    draw_center(6, 188, 32, tbuf, BLACK);

    select_font(0);
    sprintf(tbuf, "Âm: %d/%d · %s %s", g_ldate + 1, (g_lmonth & 0x7F) + 1,
            can_str[(g_lyear + 6) % 10], chi_str[(g_lyear + 8) % 12]);
    draw_center(6, 188, 68, tbuf, RED);

    draw_round_rect(200, 6, UI_W - 5, 92, BLACK);
    draw_round_box(200, 6, UI_W - 5, 24, RED);
    sprintf(tbuf, "THÁNG %d", g_month + 1);
    draw_center(200, UI_W - 205, 7, tbuf, WHITE);
    select_font(4);
    sprintf(tbuf, "%d", g_date + 1);
    draw_center(200, UI_W - 205, 30, tbuf, BLACK);
    select_font(0);
    draw_center(200, UI_W - 205, 68, wday_vn[g_wday], (g_wday == 0) ? RED : BLACK);

    draw_hline(97, 6, UI_W - 7, BLACK);
    int cell = (UI_W - 12) / 7;
    for (int i = 0; i < 7; i++) {
        int x = 6 + i * cell;
        if (i == g_wday) {
            draw_round_box(x + 2, 101, x + cell - 3, 121, RED);
            draw_center(x, cell, 104, wd_short[i], WHITE);
        } else {
            draw_center(x, cell, 104, wd_short[i], (i == 0) ? RED : BLACK);
        }
    }
}

static void face_world_clock(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    draw_header("GIỜ THẾ GIỚI", wday_vn[g_wday], RED);

    select_font(4);
    fmt_clock_str(tbuf);
    draw_center(8, 136, 32, tbuf, BLACK);
    select_font(0);
    draw_center(8, 136, 68, "VIỆT NAM (UTC+7)", BLACK);

    draw_vline(148, 28, 92, RED);

    int total_min = g_hour * 60 + g_minute + g_tz2_offset_min;
    while (total_min < 0) total_min += 1440;
    total_min %= 1440;
    select_font(4);
    sprintf(tbuf, "%02d:%02d", total_min / 60, total_min % 60);
    draw_center(152, 136, 32, tbuf, BLACK);
    select_font(0);
    draw_center(152, 136, 68, g_tz2_label[0] ? g_tz2_label : "TOKYO", RED);

    draw_hline(97, 8, UI_W - 9, BLACK);
    fmt_volt(vbuf);
    sprintf(tbuf, "%02d/%02d/%04d · %d°C · %s", g_date + 1, g_month + 1, g_year, g_temperature, vbuf);
    draw_center(0, UI_W, 104, tbuf, BLACK);
}

static void face_pomodoro(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    sprintf(tbuf, "%02d:%02d · %s", g_hour, g_minute, vbuf);
    draw_header("POMODORO", tbuf, RED);

    select_font(1);
    sprintf(tbuf, "%02d:00", g_timer_rem);
    draw_center(0, UI_W, 29, tbuf, BLACK);

    draw_rect(18, 90, UI_W - 19, 100, RED);
    if (g_timer_total > 0) {
        int fw = ((UI_W - 40) * (g_timer_total - g_timer_rem)) / g_timer_total;
        if (fw > 0) draw_box(20, 92, 20 + fw, 98, BLACK);
    }
    select_font(0);
    const char *st = (g_timer_state == 1) ? "ĐANG CHẠY" :
                     (g_timer_state == 2) ? "TẠM DỪNG" :
                     (g_timer_state == 3) ? "HOÀN THÀNH!" : "Sẵn sàng (đặt từ app)";
    draw_center(0, UI_W, 105, st, (g_timer_state == 3) ? RED : BLACK);
}

static void face_quote_card(void) {
    char tbuf[32], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    sprintf(tbuf, "%02d:%02d · %s", g_hour, g_minute, vbuf);
    draw_header("GHI CHÚ / TRÍCH DẪN", tbuf, RED);
    draw_round_rect(6, 27, UI_W - 7, UI_H - 6, BLACK);
    select_font(0);
    draw_text_wrapped(12, 33, UI_W - 24, 17, 5,
                      g_note_text[0] ? g_note_text : "Gửi câu nói / ghi chú tiếng Việt từ app EPD Clock M3!", BLACK);
}

static void face_info(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    draw_header("THÔNG TIN HỆ THỐNG", "nRF52811", RED);
    select_font(0);
    sprintf(tbuf, "Tên BLE: %s", g_dev_name);
    draw_text(10, 29, tbuf, BLACK);
    sprintf(tbuf, "Pin: %s (%d%%) · Nhiệt: %d°C", vbuf, g_batt_pct, g_temperature);
    draw_text(10, 48, tbuf, BLACK);
    draw_text(10, 67, "Màn: 2.9\" BWR 296×128 (SoluM M3)", RED);
    sprintf(tbuf, "FW: 0x%08lX · Uptime: %ldm", (unsigned long)EPD_FW_VERSION, (long)(g_cal_minute < 0 ? 0 : g_cal_minute));
    draw_text(10, 86, tbuf, BLACK);
    draw_text(10, 105, "Nút 1: Đổi mặt · Nút 2: Làm mới", BLACK);
}

static void face_analog_split(void) {
    char tbuf[32], vbuf[16];
    fb_clear(WHITE);
    int cx = 64, cy = 64, r = 54;
    draw_circle(cx, cy, r, BLACK);
    draw_circle(cx, cy, r - 1, BLACK);
    static const int8_t sx[12] = { 0, 25, 43, 50, 43, 25, 0, -25, -43, -50, -43, -25 };
    static const int8_t sy[12] = { -50, -43, -25, 0, 25, 43, 50, 43, 25, 0, -25, -43 };
    for (int i = 0; i < 12; i++)
        draw_box(cx + sx[i] - 1, cy + sy[i] - 1, cx + sx[i] + 1, cy + sy[i] + 1, (i % 3 == 0) ? RED : BLACK);

    static const int8_t sin60[16] = { 0, 10, 21, 31, 41, 50, 59, 67, 74, 81, 87, 91, 95, 98, 99, 100 };
    int ma = g_minute % 60;
    int msx = (ma < 15) ? sin60[ma] : (ma < 30) ? sin60[30 - ma] : (ma < 45) ? -sin60[ma - 30] : -sin60[60 - ma];
    int msy = (ma < 15) ? -sin60[15 - ma] : (ma < 30) ? sin60[ma - 15] : (ma < 45) ? sin60[45 - ma] : -sin60[ma - 45];
    draw_line(cx, cy, cx + (msx * 42) / 100, cy + (msy * 42) / 100, RED);

    int ha = ((g_hour % 12) * 5 + g_minute / 12) % 60;
    int hsx = (ha < 15) ? sin60[ha] : (ha < 30) ? sin60[30 - ha] : (ha < 45) ? -sin60[ha - 30] : -sin60[60 - ha];
    int hsy = (ha < 15) ? -sin60[15 - ha] : (ha < 30) ? sin60[ha - 15] : (ha < 45) ? sin60[45 - ha] : -sin60[ha - 45];
    draw_line(cx, cy, cx + (hsx * 28) / 100, cy + (hsy * 28) / 100, BLACK);
    draw_box(cx - 2, cy - 2, cx + 2, cy + 2, BLACK);

    int rx = 132, rw = UI_W - rx - 6;
    select_font(4);
    fmt_clock_str(tbuf);
    draw_center(rx, rw, 12, tbuf, BLACK);
    draw_hline(40, rx + 4, UI_W - 8, RED);
    select_font(0);
    draw_center(rx, rw, 47, wday_vn[g_wday], (g_wday == 0) ? RED : BLACK);
    sprintf(tbuf, "%02d/%02d/%04d", g_date + 1, g_month + 1, g_year);
    draw_center(rx, rw, 66, tbuf, BLACK);
    sprintf(tbuf, "Âm: %d/%d", g_ldate + 1, (g_lmonth & 0x7F) + 1);
    draw_center(rx, rw, 84, tbuf, RED);
    fmt_volt(vbuf);
    sprintf(tbuf, "%s · %d°C", vbuf, g_temperature);
    draw_center(rx, rw, 103, tbuf, BLACK);
}

static void face_cal_split(void) {
    char tbuf[32], vbuf[16];
    fb_clear(WHITE);
    int rx = 210, rw = UI_W - rx - 4;
    int cell = (rx - 12) / 7;
    select_font(0);
    sprintf(tbuf, "Tháng %d / %d", g_month + 1, g_year);
    draw_text(6, 6, tbuf, RED);
    draw_month_grid(6, cell, 24, 14, 5);
    sprintf(tbuf, "Âm: %d/%d · %d°C", g_ldate + 1, (g_lmonth & 0x7F) + 1, g_temperature);
    draw_text(6, 108, tbuf, BLACK);

    draw_vline(rx - 4, 6, UI_H - 7, BLACK);
    select_font(4);
    sprintf(tbuf, "%02d", g_hour);
    draw_center(rx, rw, 8, tbuf, BLACK);
    draw_box(rx + 10, 35, UI_W - 14, 38, RED);
    sprintf(tbuf, "%02d", g_minute);
    draw_center(rx, rw, 44, tbuf, BLACK);
    select_font(0);
    fmt_volt(vbuf);
    draw_center(rx, rw, 76, vbuf, BLACK);
    draw_bt_icon(rx + 14, 96, BLACK);
    draw_batt_icon(rx + 36, 98);
}

static void face_minimal(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    select_font(1);
    fmt_clock_str(tbuf);
    draw_center(0, UI_W, 26, tbuf, BLACK);
    draw_hline(86, 32, UI_W - 33, RED);
    select_font(0);
    fmt_volt(vbuf);
    sprintf(tbuf, "%s · %02d/%02d/%04d · Âm %d/%d · %s",
            wday_vn[g_wday], g_date + 1, g_month + 1, g_year,
            g_ldate + 1, (g_lmonth & 0x7F) + 1, vbuf);
    draw_center(0, UI_W, 96, tbuf, BLACK);
}

static void face_horse(void) {
    char tbuf[40], vbuf[16];
    fb_clear(WHITE);
    int div_y = UI_H - 22;
    int col1_w = 56, col2_x = 62, col2_w = 68, col3_x = 136, col3_w = UI_W - col3_x - 6;

    select_font(4);
    sprintf(tbuf, "%02d", g_year / 100);
    draw_center(4, col1_w, 8, tbuf, BLACK);
    draw_hline(32, 16, col1_w - 12, RED);
    sprintf(tbuf, "%02d", g_year % 100);
    draw_center(4, col1_w, 38, tbuf, RED);
    select_font(0);
    draw_center(4, col1_w, 72, wday_vn[g_wday], (g_wday == 0) ? RED : BLACK);
    draw_vline(col2_x - 3, 6, div_y - 3, BLACK);

    sprintf(tbuf, "Tháng %02d", g_month + 1);
    draw_center(col2_x, col2_w, 8, tbuf, BLACK);
    draw_bitmap_mono(col2_x + (col2_w - 44) / 2, 27, 44, 32, bmp_horse_44x32, RED);
    fmt_clock_str(tbuf);
    draw_center(col2_x, col2_w, 72, tbuf, BLACK);
    draw_vline(col3_x - 3, 6, div_y - 3, BLACK);

    int cell = col3_w / 7;
    draw_month_grid(col3_x, cell, 8, 15, 5);

    draw_hline(div_y, 6, UI_W - 7, BLACK);
    fmt_volt(vbuf);
    sprintf(tbuf, "Âm: %d/%d (%s %s) · %s · %d°C",
            g_ldate + 1, (g_lmonth & 0x7F) + 1,
            can_str[(g_lyear + 6) % 10], chi_str[(g_lyear + 8) % 12],
            vbuf, g_temperature);
    draw_text(6, div_y + 4, tbuf, BLACK);
}

static void face_week_bar(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    sprintf(tbuf, "%02d/%02d/%04d · %s · %d°C", g_date + 1, g_month + 1, g_year, vbuf, g_temperature);
    draw_header(wday_vn[g_wday], tbuf, RED);

    select_font(1);
    fmt_clock_str(tbuf);
    draw_center(0, UI_W, 28, tbuf, BLACK);

    draw_hline(90, 6, UI_W - 7, BLACK);
    int cell = (UI_W - 12) / 7;
    select_font(0);
    for (int i = 0; i < 7; i++) {
        int x = 6 + i * cell;
        if (i == g_wday) {
            draw_round_box(x + 2, 95, x + cell - 3, 121, RED);
            draw_center(x, cell, 100, wd_short[i], WHITE);
        } else {
            draw_center(x, cell, 100, wd_short[i], (i == 0) ? RED : BLACK);
        }
    }
}

static void face_dashboard(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    draw_header("BẢNG ĐIỀU KHIỂN", vbuf, RED);
    select_font(4);
    fmt_clock_str(tbuf);
    draw_text(10, 30, tbuf, BLACK);
    select_font(0);
    sprintf(tbuf, "%s, %02d/%02d", wday_vn[g_wday], g_date + 1, g_month + 1);
    draw_text(10, 66, tbuf, RED);
    sprintf(tbuf, "Âm: %d/%d · %d°C", g_ldate + 1, (g_lmonth & 0x7F) + 1, g_temperature);
    draw_text(10, 86, tbuf, BLACK);
    draw_vline(148, 28, 122, BLACK);
    draw_text(156, 30, "Ghi chú:", RED);
    draw_text_wrapped(156, 48, UI_W - 162, 16, 4,
                      g_note_text[0] ? g_note_text : "Chưa có ghi chú từ app", BLACK);
}

static void face_progress(void) {
    char tbuf[48], vbuf[16];
    fb_clear(WHITE);
    fmt_volt(vbuf);
    sprintf(tbuf, "%02d:%02d · %s", g_hour, g_minute, vbuf);
    draw_header("TIẾN ĐỘ THỜI GIAN", tbuf, RED);

    int mdays = get_month_days(g_year, g_month);
    int doy = g_date + 1;
    for (int m = 0; m < g_month; m++) doy += get_month_days(g_year, m);
    int ydays = get_month_days(g_year, 1) == 29 ? 366 : 365;

    const char *labels[4] = { "Ngày", "Tháng", "Năm", "Tuần" };
    int vals[4] = { g_hour * 60 + g_minute, g_date + 1, doy, (g_wday == 0 ? 7 : g_wday) };
    int maxs[4] = { 1440, mdays, ydays, 7 };

    select_font(0);
    for (int i = 0; i < 4; i++) {
        int y = 28 + i * 24;
        int pct = (vals[i] * 100) / maxs[i];
        draw_text(8, y, labels[i], BLACK);
        sprintf(tbuf, "%d%%", pct);
        draw_text(UI_W - 8 - text_width(tbuf), y, tbuf, RED);
        draw_rect(64, y + 2, UI_W - 46, y + 12, BLACK);
        int bw = ((UI_W - 114) * pct) / 100;
        if (bw > 0) draw_box(66, y + 4, 66 + bw, y + 10, (i == 0 || i == 2) ? RED : BLACK);
    }
}

void clock_render_and_refresh(int fast) {
    if (g_cal_minute < 0 && g_clock_face != 2 && g_clock_face != 14) {
        face_setup();
        epd_refresh_bwr();
        return;
    }

    switch (g_clock_face) {
    case 0:  face_big_clock(0); break;
    case 1:  face_month_calendar(); break;
    case 2:
        if (!g_has_custom_img) face_picture_empty();
        break;
    case 3:  face_event_countdown(); break;
    case 4:  face_tearoff_card(); break;
    case 5:  face_minimal(); break;
    case 6:  face_quote_card(); break;
    case 7:  face_pomodoro(); break;
    case 8:  face_progress(); break;
    case 9:  face_world_clock(); break;
    case 10: face_analog_split(); break;
    case 11: face_horse(); break;
    case 12: face_cal_split(); break;
    case 13: face_info(); break;
    case 14: face_setup(); break;
    default: face_big_clock(0); break;
    }

    if (fast) epd_refresh_fast();
    else      epd_refresh_bwr();
}
