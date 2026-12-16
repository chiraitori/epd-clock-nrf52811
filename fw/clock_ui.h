#ifndef CLOCK_UI_H
#define CLOCK_UI_H

#include <stdint.h>

#define FACE_COUNT     15
#define EPD_FW_VERSION 0xA50F0018U

extern uint16_t g_year;
extern uint8_t  g_month, g_date, g_wday;
extern uint8_t  g_hour, g_minute, g_second;
extern uint8_t  g_lyear, g_lmonth, g_ldate;
extern int32_t  g_cal_minute;
extern uint8_t  g_h24_format;
extern uint8_t  g_clock_face;
extern int8_t   g_sleep_begin, g_sleep_end;
extern int8_t   g_temperature;
extern uint16_t g_batt_mv;
extern uint8_t  g_batt_pct;
extern uint8_t  g_ble_connected;
extern uint8_t  g_has_custom_img;
extern char     g_dev_name[24];

extern char     g_ev_text[48];
extern int32_t  g_ev_day;
extern char     g_note_text[160];
extern uint16_t g_timer_total, g_timer_rem;
extern uint8_t  g_timer_state;
extern int16_t  g_tz2_offset_min;
extern char     g_tz2_label[12];

void clock_reset_state(void);
void clock_set_from_pkt(const uint8_t *buf);
int  clock_tick_1s(void); // returns 1 if minute changed
int32_t day_serial(int y, int m, int d);
void clock_render_and_refresh(int fast);

#endif
