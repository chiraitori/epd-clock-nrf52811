#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "nrf.h"
#include "nrf_sdm.h"
#include "nrf_sdh.h"
#include "nrf_sdh_ble.h"
#include "nrf_sdh_soc.h"
#include "app_timer.h"
#include "app_error.h"
#include "ble.h"
#include "ble_gap.h"
#include "ble_gatts.h"
#include "ble_advdata.h"
#include "ble_conn_params.h"
#include "nrf_ble_gatt.h"
#include "nrf_pwr_mgmt.h"
#include "epd_nrf.h"
#include "clock_ui.h"

#define APP_BLE_CONN_CFG_TAG 1
#define APP_BLE_OBSERVER_PRIO 3

#define PIN_LED_R 16
#define PIN_LED_G 17
#define PIN_LED_B 18
#define PIN_BTN1  28
#define PIN_BTN2  29

NRF_BLE_GATT_DEF(m_gatt);
APP_TIMER_DEF(m_sec_timer);
APP_TIMER_DEF(m_led_timer);

static uint16_t m_conn_handle = BLE_CONN_HANDLE_INVALID;
static uint8_t  m_adv_handle = BLE_GAP_ADV_SET_HANDLE_NOT_SET;
static uint8_t  m_adv_buf[BLE_GAP_ADV_SET_DATA_SIZE_MAX];
static uint8_t  m_sr_buf[BLE_GAP_ADV_SET_DATA_SIZE_MAX];

static uint16_t m_svc_handle;
static ble_gatts_char_handles_t m_char_ff01; // Read + Notify (27B status)
static ble_gatts_char_handles_t m_char_ff02; // Write + WriteNoRsp (cmd)

static volatile uint8_t g_need_refresh = 1;
static volatile uint8_t g_refresh_fast = 0;
static volatile uint8_t g_need_push = 0;
static volatile uint8_t g_tick_1s_flag = 0;
static volatile uint8_t g_img_rx_active = 0;
static volatile uint32_t g_rtc_last_cnt = 0;
static volatile uint32_t g_sync_seq = 0;
static volatile uint8_t  g_skip_next_sec = 0;
static int16_t  g_fixup_val = 0;
static int32_t  g_fixup_period_min = 0;
static int32_t  g_fixup_rem_min = 0;
static uint8_t g_btn1_prev = 1, g_btn2_prev = 1;

#define TICKS_PER_SEC APP_TIMER_TICKS(1000)

// BLE OTA (0xA0..0xA4) staging at 0x24000..0x2FFFF (48 KB)
#define OTA_STAGE_ADDR 0x00024000UL
#define OTA_APP_ADDR   0x00019000UL
#define OTA_MAX_SIZE   0x0000B000UL
__attribute__((aligned(4))) static uint8_t ota_buf[256];
__attribute__((aligned(4))) static uint8_t ota_wr_buf[256];
static uint32_t ota_total_bytes = 0;
static uint32_t ota_page_idx = 0;
static uint32_t ota_erased_end = 0;
static volatile uint32_t g_ota_write_dst = 0;
static volatile uint8_t g_ota_erase_all = 0;
static volatile uint8_t g_ota_page_pending = 0;
static volatile uint8_t g_flash_busy = 0;
static volatile uint8_t g_ota_commit = 0;

static void soc_evt_handler(uint32_t evt_id, void *p_ctx) {
    (void)p_ctx;
    if (evt_id == NRF_EVT_FLASH_OPERATION_SUCCESS || evt_id == NRF_EVT_FLASH_OPERATION_ERROR) {
        g_flash_busy = 0;
    }
}
NRF_SDH_SOC_OBSERVER(m_soc_obs, 0, soc_evt_handler, NULL);

static void wait_flash_idle(void) {
    while (g_flash_busy) {
        sd_app_evt_wait();
    }
}

__attribute__((section(".data"), noinline))
static void ota_commit_from_ram(uint32_t payload_bytes) {
    __disable_irq();
    // Erase app pages 0x19000..0x23FFF
    NRF_NVMC->CONFIG = 2; // Erase enable
    while (!(NRF_NVMC->READY & 1));
    for (uint32_t pg = OTA_APP_ADDR; pg < OTA_STAGE_ADDR; pg += 0x1000) {
        NRF_NVMC->ERASEPAGE = pg;
        while (!(NRF_NVMC->READY & 1));
    }
    // Copy staging (OTA_STAGE_ADDR + 64) -> OTA_APP_ADDR
    NRF_NVMC->CONFIG = 1; // Write enable
    while (!(NRF_NVMC->READY & 1));
    volatile uint32_t *dst = (volatile uint32_t *)OTA_APP_ADDR;
    const uint32_t *src = (const uint32_t *)(OTA_STAGE_ADDR + 64);
    uint32_t words = (payload_bytes + 3) >> 2;
    for (uint32_t i = 0; i < words; i++) {
        dst[i] = src[i];
        while (!(NRF_NVMC->READY & 1));
    }
    NRF_NVMC->CONFIG = 0;
    while (!(NRF_NVMC->READY & 1));
    // SYSRESETREQ via AIRCR
    *(volatile uint32_t *)0xE000ED0CUL = 0x05FA0004UL;
    for (;;);
}

void app_error_fault_handler(uint32_t id, uint32_t pc, uint32_t info) {
    (void)id; (void)pc; (void)info;
    NVIC_SystemReset();
}

static void led_pulse(uint8_t pin, uint32_t ms) {
    NRF_P0->OUTCLR = (1 << pin);
    for (volatile uint32_t i = 0; i < ms * 6000; i++) __asm volatile("nop");
    NRF_P0->OUTSET = (1 << pin);
}

#define LED_ALL_MASK ((1U << PIN_LED_R) | (1U << PIN_LED_G) | (1U << PIN_LED_B))
static uint8_t  g_led_mask = 0;
static uint8_t  g_led_mode = 0; /* 0=off, 1=solid, 2=blink, 3=police, 4=SOS */
static uint8_t  g_led_on_t = 3;
static uint8_t  g_led_off_t = 3;
static uint16_t g_led_rem_t = 0;
static uint16_t g_led_phase = 0;

static void led_set_rgb(uint8_t mask) {
    NRF_P0->OUTSET = LED_ALL_MASK;
    uint32_t clr = 0;
    if (mask & 1) clr |= (1U << PIN_LED_R);
    if (mask & 2) clr |= (1U << PIN_LED_G);
    if (mask & 4) clr |= (1U << PIN_LED_B);
    if (clr) NRF_P0->OUTCLR = clr;
}

static void led_timer_handler(void *p_ctx) {
    (void)p_ctx;
    if (g_led_mode == 0) {
        led_set_rgb(0);
        app_timer_stop(m_led_timer);
        return;
    }
    if (g_led_rem_t > 0) {
        g_led_rem_t--;
        if (g_led_rem_t == 0) {
            g_led_mode = 0;
            led_set_rgb(0);
            app_timer_stop(m_led_timer);
            return;
        }
    }
    if (g_led_mode == 1) {
        led_set_rgb(g_led_mask);
    } else if (g_led_mode == 2) {
        uint16_t period = (uint16_t)g_led_on_t + (uint16_t)g_led_off_t;
        if (period == 0) period = 1;
        uint16_t pos = g_led_phase % period;
        led_set_rgb((pos < g_led_on_t) ? g_led_mask : 0);
        g_led_phase++;
    } else if (g_led_mode == 3) {
        uint16_t half = g_led_on_t ? g_led_on_t : 2;
        uint16_t step = (g_led_phase / half) & 1;
        led_set_rgb(step ? 4 : 1);
        g_led_phase++;
    } else if (g_led_mode == 4) {
        static const uint8_t sos_pat[22] = {
            1,0,1,0,1,0, 1,1,1,0,1,1,1,0,1,1,1,0, 1,0,1,0
        };
        uint16_t idx = (g_led_phase / 2) % 26;
        led_set_rgb((idx < 22 && sos_pat[idx]) ? g_led_mask : 0);
        g_led_phase++;
    }
}

static void led_apply_cmd(uint8_t mask, uint8_t mode, uint8_t on_t, uint8_t off_t, uint8_t sec) {
    app_timer_stop(m_led_timer);
    if (mode == 0 || (mask == 0 && mode != 3)) {
        g_led_mode = 0;
        led_set_rgb(0);
        return;
    }
    g_led_mask = mask & 7;
    g_led_mode = mode;
    g_led_on_t = on_t ? on_t : 1;
    g_led_off_t = off_t;
    g_led_rem_t = (sec > 0) ? (uint16_t)sec * 10U : 0;
    g_led_phase = 0;
    led_timer_handler(NULL);
    app_timer_start(m_led_timer, APP_TIMER_TICKS(100), NULL);
}

static void sensors_update(void) {
    int32_t temp_raw = 0;
    if (sd_temp_get(&temp_raw) == NRF_SUCCESS) {
        g_temperature = (int8_t)(temp_raw / 4);
    }

    // Read VDD via SAADC (CH0 = VDD, Gain 1/6, Ref 0.6V, 10-bit -> 3.6V full scale)
    static volatile int16_t adc_res = 0;
    NRF_SAADC->ENABLE = 1;
    NRF_SAADC->RESOLUTION = 1; // 10-bit
    NRF_SAADC->CH[0].PSELP = 9; // VDD
    NRF_SAADC->CH[0].PSELN = 0;
    NRF_SAADC->CH[0].CONFIG = (0 << 8) | (0 << 12); // Gain 1/6, Internal 0.6V ref
    NRF_SAADC->RESULT.PTR = (uint32_t)&adc_res;
    NRF_SAADC->RESULT.MAXCNT = 1;
    NRF_SAADC->EVENTS_END = 0;
    NRF_SAADC->TASKS_START = 1;
    NRF_SAADC->TASKS_SAMPLE = 1;
    for (uint32_t t = 0; t < 10000 && !NRF_SAADC->EVENTS_END; t++);
    NRF_SAADC->TASKS_STOP = 1;
    NRF_SAADC->ENABLE = 0;

    if (adc_res > 0) {
        uint32_t mv = ((uint32_t)adc_res * 3600U) / 1024U;
        g_batt_mv = (uint16_t)mv;
        if (mv >= 3000) g_batt_pct = 100;
        else if (mv <= 2100) g_batt_pct = 0;
        else g_batt_pct = (uint8_t)(((mv - 2100U) * 100U) / 900U);
    }
}

static void clock_gatt_sync(uint8_t send_notify) {
    uint8_t pkt[27];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = g_year & 0xFF;
    pkt[1] = (g_year >> 8) & 0xFF;
    pkt[2] = g_month;
    pkt[3] = g_date + 1;
    pkt[4] = g_hour;
    pkt[5] = g_minute;
    pkt[6] = g_second;
    pkt[7] = (uint8_t)(g_cal_minute & 0xFF);
    pkt[8] = (uint8_t)((g_cal_minute >> 8) & 0xFF);
    pkt[9] = (uint8_t)((g_cal_minute >> 16) & 0xFF);
    pkt[10] = (uint8_t)((g_cal_minute >> 24) & 0xFF);
    pkt[11] = (uint8_t)(g_fixup_val & 0xFF);
    pkt[12] = (uint8_t)((g_fixup_val >> 8) & 0xFF);
    pkt[13] = UI_W & 0xFF;
    pkt[14] = (UI_W >> 8) & 0xFF;
    pkt[15] = UI_H & 0xFF;
    pkt[16] = (UI_H >> 8) & 0xFF;
    pkt[17] = 0x23; // EPD_BWR | ROTATE_3
    pkt[18] = g_clock_face;
    pkt[19] = (uint8_t)g_temperature;
    pkt[20] = g_timer_rem & 0xFF;
    pkt[21] = (g_timer_rem >> 8) & 0xFF;
    pkt[22] = g_timer_state;
    pkt[23] = (uint8_t)(g_tz2_offset_min & 0xFF);
    pkt[24] = (uint8_t)((g_tz2_offset_min >> 8) & 0xFF);
    pkt[25] = EPD_FW_VERSION & 0xFF;
    pkt[26] = (EPD_FW_VERSION >> 8) & 0xFF;

    ble_gatts_value_t val = { .len = sizeof(pkt), .offset = 0, .p_value = pkt };
    sd_ble_gatts_value_set(m_conn_handle, m_char_ff01.value_handle, &val);

    uint8_t mv_pkt[2] = { (uint8_t)(g_batt_mv & 0xFF), (uint8_t)(g_batt_mv >> 8) };
    ble_gatts_value_t v2 = { .len = 2, .offset = 0, .p_value = mv_pkt };
    sd_ble_gatts_value_set(m_conn_handle, m_char_ff02.value_handle, &v2);

    if (send_notify && m_conn_handle != BLE_CONN_HANDLE_INVALID) {
        uint16_t len = sizeof(pkt);
        ble_gatts_hvx_params_t hvx = {
            .handle = m_char_ff01.value_handle,
            .type   = BLE_GATT_HVX_NOTIFICATION,
            .offset = 0,
            .p_len  = &len,
            .p_data = pkt
        };
        sd_ble_gatts_hvx(m_conn_handle, &hvx);
    }
}

static void clock_push_ble(void) {
    clock_gatt_sync(1);
}

static void advance_rtc_ticks(uint8_t in_main_loop) {
    uint32_t seq = g_sync_seq;
    uint32_t base = g_rtc_last_cnt;
    uint32_t now_cnt = app_timer_cnt_get();
    uint32_t diff = app_timer_cnt_diff_compute(now_cnt, base);
    if (diff >= 0x00800000UL) return; /* guard against negative wrap */
    uint8_t ticked = 0;
    while (diff >= TICKS_PER_SEC) {
        if (seq != g_sync_seq) return; /* concurrent 0x91 time sync */
        diff -= TICKS_PER_SEC;
        base = (base + TICKS_PER_SEC) & 0x00FFFFFFUL;
        g_rtc_last_cnt = base;
        ticked = 1;
        if (g_skip_next_sec) {
            g_skip_next_sec = 0;
            continue;
        }
        if (clock_tick_1s()) {
            if (g_fixup_val != 0 && g_fixup_period_min > 0 && --g_fixup_rem_min <= 0) {
                g_fixup_rem_min = g_fixup_period_min;
                if (g_fixup_val > 0) {
                    /* Clock was fast: safely skip next real second without moving RTC anchor ahead */
                    g_skip_next_sec = 1;
                } else {
                    /* Clock was slow: advance 1 extra second */
                    clock_tick_1s();
                }
            }
            if (in_main_loop) {
                sensors_update();
            }
            int sleeping = (g_sleep_begin >= 0 && g_sleep_end >= 0 && g_sleep_begin != g_sleep_end) &&
                ((g_sleep_begin < g_sleep_end) ? (g_hour >= g_sleep_begin && g_hour < g_sleep_end)
                                               : (g_hour >= g_sleep_begin || g_hour < g_sleep_end));
            if (!sleeping && g_cal_minute >= 0 && !g_img_rx_active &&
                g_clock_face != 2 && g_clock_face != 3 && g_clock_face != 6 && g_clock_face != 14) {
                if (!g_need_refresh) {
                    g_refresh_fast = (g_minute != 0);
                } else if (g_minute == 0) {
                    g_refresh_fast = 0;
                }
                g_need_refresh = 1;
            }
        }
    }
    if (ticked && m_conn_handle != BLE_CONN_HANDLE_INVALID) {
        clock_gatt_sync(0);
    }
}

void epd_idle_hook(void) {
    advance_rtc_ticks(0);
    if (g_need_push) {
        g_need_push = 0;
        clock_push_ble();
    }
}

static void handle_ble_cmd(const uint8_t *v, uint16_t len) {
    if (len < 1) return;
    switch (v[0]) {
    case 0x8F:
        if (len >= 3 && v[1] == 0x52 && v[2] == 0x54) {
            g_img_rx_active = 0;
            g_fixup_val = 0;
            g_fixup_period_min = 0;
            g_fixup_rem_min = 0;
            g_skip_next_sec = 0;
            clock_reset_state();
            g_refresh_fast = 0;
            g_need_refresh = 1;
            g_need_push = 1;
        }
        break;
    case 0x90:
        g_h24_format = !g_h24_format;
        g_refresh_fast = 0;
        g_need_refresh = 1;
        g_need_push = 1;
        break;
    case 0x91:
        if (len >= 12) {
            g_sync_seq++;
            g_skip_next_sec = 0;
            g_tick_1s_flag = 0;
            app_timer_stop(m_sec_timer);
            clock_set_from_pkt(v);
            app_timer_start(m_sec_timer, TICKS_PER_SEC, NULL);
            g_rtc_last_cnt = app_timer_cnt_get();
            g_refresh_fast = 0;
            g_need_refresh = 1;
            g_need_push = 1;
        }
        break;
    case 0x92:
        if (len >= 3 && g_cal_minute > 0) {
            int16_t d = (int16_t)(v[1] | (v[2] << 8));
            int32_t abs_d = (d < 0) ? -d : d;
            if (abs_d > 0) {
                g_fixup_val = d;
                g_fixup_period_min = g_cal_minute / abs_d;
                if (g_fixup_period_min < 1) g_fixup_period_min = 1;
                g_fixup_rem_min = g_fixup_period_min;
            }
        }
        g_cal_minute = 0;
        g_need_push = 1;
        break;
    case 0x93:
        if (len >= 2) {
            g_img_rx_active = 0;
            g_clock_face = (v[1] < FACE_COUNT) ? v[1] : (v[1] % FACE_COUNT);
            g_refresh_fast = 0;
            g_need_refresh = 1;
            g_need_push = 1;
        }
        break;
    case 0x94:
        g_img_rx_active = 0;
        g_clock_face = (g_clock_face + 1) % FACE_COUNT;
        g_refresh_fast = 0;
        g_need_refresh = 1;
        g_need_push = 1;
        break;
    case 0x95:
        g_refresh_fast = 0;
        g_need_refresh = 1;
        break;
    case 0x96:
        if (len >= 3) {
            if (v[1] == 0xFF || v[2] == 0xFF || v[1] > 23 || v[2] > 23) {
                g_sleep_begin = -1; g_sleep_end = -1;
            } else {
                g_sleep_begin = (int8_t)v[1]; g_sleep_end = (int8_t)v[2];
            }
            g_refresh_fast = 0;
            g_need_refresh = 1;
        }
        break;
    case 0x97:
        if (len >= 5) {
            int y = v[1] | (v[2] << 8), m = v[3], d = v[4];
            if (y >= 2000 && m >= 1 && m <= 12 && d >= 1 && d <= 31)
                g_ev_day = day_serial(y, m, d);
            int n = len - 5;
            if (n > (int)sizeof(g_ev_text) - 1) n = sizeof(g_ev_text) - 1;
            if (n > 0) memcpy(g_ev_text, v + 5, n);
            g_ev_text[n] = 0;
            g_img_rx_active = 0;
            g_clock_face = 3;
            g_refresh_fast = 0;
            g_need_refresh = 1;
            g_need_push = 1;
        }
        break;
    case 0x98:
    {
        int cur = (int)strlen(g_note_text);
        int n = len - 1;
        if (n > (int)sizeof(g_note_text) - 1 - cur) n = (int)sizeof(g_note_text) - 1 - cur;
        if (n > 0) { memcpy(g_note_text + cur, v + 1, n); g_note_text[cur + n] = 0; }
        if (g_clock_face == 3 || g_clock_face == 6 || g_clock_face == 11) {
            g_refresh_fast = 0;
            g_need_refresh = 1;
        }
    } break;
    case 0x99:
        g_note_text[0] = 0;
        if (g_clock_face == 3 || g_clock_face == 6 || g_clock_face == 11) {
            g_refresh_fast = 0;
            g_need_refresh = 1;
        }
        break;
    case 0x9A:
        if (len >= 4) {
            int plane = v[1];
            int off = v[2] | (v[3] << 8);
            int n = len - 4;
            g_img_rx_active = 1;
            g_clock_face = 2;
            g_need_refresh = 0;
            if (plane < 2 && n > 0 && off + n <= FB_BYTES) {
                memcpy((plane ? fb_rr : fb_bw) + off, v + 4, n);
            }
        }
        break;
    case 0x9B:
        g_img_rx_active = 0;
        for (int i = 0; i < FB_BYTES; i++) {
            fb_bw[i] |= fb_rr[i];
        }
        g_has_custom_img = 1;
        g_clock_face = 2;
        g_refresh_fast = 0;
        g_need_refresh = 1;
        g_need_push = 1;
        break;
    case 0x9C:
    {
        int sub = (len >= 2) ? v[1] : 0;
        if (sub == 1 && len >= 4) {
            int mins = v[2] | (v[3] << 8);
            if (mins < 1) mins = 1; if (mins > 999) mins = 999;
            g_timer_total = (uint16_t)mins;
            g_timer_rem = (uint16_t)mins;
            g_timer_state = 1;
            g_img_rx_active = 0;
            g_clock_face = 7;
        } else if (sub == 2) {
            if (g_timer_state == 1) g_timer_state = 2;
            else if (g_timer_state == 2 && g_timer_rem > 0) g_timer_state = 1;
        } else {
            g_timer_total = 0; g_timer_rem = 0; g_timer_state = 0;
        }
        g_refresh_fast = 0;
        g_need_refresh = 1;
        g_need_push = 1;
    } break;
    case 0x9D:
        if (len >= 3) {
            g_tz2_offset_min = (int16_t)(v[1] | (v[2] << 8));
            int n = len - 3;
            if (n > (int)sizeof(g_tz2_label) - 1) n = sizeof(g_tz2_label) - 1;
            if (n > 0) memcpy(g_tz2_label, v + 3, n);
            g_tz2_label[n] = 0;
            g_img_rx_active = 0;
            g_clock_face = 9;
            g_refresh_fast = 0;
            g_need_refresh = 1;
            g_need_push = 1;
        }
        break;
    default:
        if (v[0] == 0xA0 && len >= 4) {
            ota_total_bytes = (uint32_t)(v[2] | (v[3] << 8));
            ota_page_idx = 0;
            ota_erased_end = OTA_STAGE_ADDR;
            g_ota_page_pending = 0;
            if (ota_total_bytes > OTA_MAX_SIZE) ota_total_bytes = 0;
            else if (ota_total_bytes > 0) g_ota_erase_all = 1;
        } else if (v[0] == 0xA2 && len >= 136 && ota_total_bytes > 0) {
            memcpy(ota_buf, v + 8, 128);
        } else if (v[0] == 0xA3 && len >= 136 && ota_total_bytes > 0) {
            memcpy(ota_buf + 128, v + 8, 128);
            uint32_t dst = OTA_STAGE_ADDR + ota_page_idx * 256U;
            if (dst + 256U <= OTA_STAGE_ADDR + OTA_MAX_SIZE) {
                memcpy(ota_wr_buf, ota_buf, 256);
                g_ota_write_dst = dst;
                g_ota_page_pending = 1;
                ota_page_idx++;
            }
        } else if (v[0] == 0xA4 && ota_total_bytes > 64) {
            g_ota_commit = 1;
        } else if (v[0] == 0xA8 && len >= 6) {
            led_apply_cmd(v[1], v[2], v[3], v[4], v[5]);
        }
        break;
    }
}

static void sec_timer_handler(void *p_ctx) {
    (void)p_ctx;
    g_tick_1s_flag = 1;
}

static void ble_evt_handler(ble_evt_t const *p_ble_evt, void *p_ctx) {
    (void)p_ctx;
    switch (p_ble_evt->header.evt_id) {
    case BLE_GAP_EVT_CONNECTED:
        m_conn_handle = p_ble_evt->evt.gap_evt.conn_handle;
        g_ble_connected = 1;
        led_pulse(PIN_LED_B, 40);
        g_need_push = 1;
        break;
    case BLE_GAP_EVT_DISCONNECTED:
        m_conn_handle = BLE_CONN_HANDLE_INVALID;
        g_ble_connected = 0;
        g_img_rx_active = 0;
        sd_ble_gap_adv_start(m_adv_handle, APP_BLE_CONN_CFG_TAG);
        break;
    case BLE_GATTS_EVT_WRITE:
    {
        const ble_gatts_evt_write_t *w = &p_ble_evt->evt.gatts_evt.params.write;
        if (w->handle == m_char_ff01.value_handle) {
            handle_ble_cmd(w->data, w->len);
        } else if (w->handle == m_char_ff01.cccd_handle && w->len == 2 && (w->data[0] & 0x01)) {
            g_need_push = 1;
        }
    } break;
    case BLE_GAP_EVT_PHY_UPDATE_REQUEST:
    {
        ble_gap_phys_t const phys = { BLE_GAP_PHY_AUTO, BLE_GAP_PHY_AUTO };
        sd_ble_gap_phy_update(p_ble_evt->evt.gap_evt.conn_handle, &phys);
    } break;
    default:
        break;
    }
}
NRF_SDH_BLE_OBSERVER(m_ble_obs, APP_BLE_OBSERVER_PRIO, ble_evt_handler, NULL);

static void services_init(void) {
    ble_uuid_t svc_uuid = { .uuid = 0xFF00, .type = BLE_UUID_TYPE_BLE };
    APP_ERROR_CHECK(sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY, &svc_uuid, &m_svc_handle));

    // 0xFF01 (HMCLOCK_LONG_VALUE): Read + Write + WriteNoRsp + Notify
    ble_gatts_char_md_t md1 = {0};
    md1.char_props.read = 1;
    md1.char_props.write = 1;
    md1.char_props.write_wo_resp = 1;
    md1.char_props.notify = 1;
    ble_gatts_attr_md_t cccd_md = {0};
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd_md.write_perm);
    cccd_md.vloc = BLE_GATTS_VLOC_STACK;
    md1.p_cccd_md = &cccd_md;

    ble_gatts_attr_md_t attr1_md = {0};
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr1_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr1_md.write_perm);
    attr1_md.vloc = BLE_GATTS_VLOC_STACK;
    attr1_md.vlen = 1;
    ble_uuid_t u1 = { .uuid = 0xFF01, .type = BLE_UUID_TYPE_BLE };
    uint8_t init_status[27] = {0};
    ble_gatts_attr_t a1 = { .p_uuid = &u1, .p_attr_md = &attr1_md, .init_len = 27, .max_len = 244, .p_value = init_status };
    APP_ERROR_CHECK(sd_ble_gatts_characteristic_add(m_svc_handle, &md1, &a1, &m_char_ff01));

    // 0xFF02 (HMCLOCK_ADC1): Read + Notify (2-byte battery mV)
    ble_gatts_char_md_t md2 = {0};
    md2.char_props.read = 1;
    md2.char_props.notify = 1;
    ble_gatts_attr_md_t attr2_md = {0};
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr2_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_NO_ACCESS(&attr2_md.write_perm);
    attr2_md.vloc = BLE_GATTS_VLOC_STACK;
    attr2_md.vlen = 1;
    ble_uuid_t u2 = { .uuid = 0xFF02, .type = BLE_UUID_TYPE_BLE };
    uint8_t init_adc[2] = {0xB8, 0x0B};
    ble_gatts_attr_t a2 = { .p_uuid = &u2, .p_attr_md = &attr2_md, .init_len = 2, .max_len = 2, .p_value = init_adc };
    APP_ERROR_CHECK(sd_ble_gatts_characteristic_add(m_svc_handle, &md2, &a2, &m_char_ff02));
}

static void ble_init(void) {
    uint32_t ram_start = 0;
    APP_ERROR_CHECK(nrf_sdh_enable_request());
    APP_ERROR_CHECK(nrf_sdh_ble_default_cfg_set(APP_BLE_CONN_CFG_TAG, &ram_start));
    APP_ERROR_CHECK(nrf_sdh_ble_enable(&ram_start));

    uint32_t id = NRF_FICR->DEVICEADDR[0];
    sprintf(g_dev_name, "DLG-CLOCK-%04X", (unsigned)(id & 0xFFFF));

    ble_gap_conn_sec_mode_t sec;
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&sec);
    APP_ERROR_CHECK(sd_ble_gap_device_name_set(&sec, (const uint8_t *)g_dev_name, (uint16_t)strlen(g_dev_name)));

    ble_gap_conn_params_t cp = {
        .min_conn_interval = MSEC_TO_UNITS(20, UNIT_1_25_MS),
        .max_conn_interval = MSEC_TO_UNITS(60, UNIT_1_25_MS),
        .slave_latency     = 0,
        .conn_sup_timeout  = MSEC_TO_UNITS(4000, UNIT_10_MS)
    };
    APP_ERROR_CHECK(sd_ble_gap_ppcp_set(&cp));

    APP_ERROR_CHECK(nrf_ble_gatt_init(&m_gatt, NULL));
    APP_ERROR_CHECK(nrf_ble_gatt_att_mtu_periph_set(&m_gatt, 247));

    services_init();

    ble_uuid_t adv_uuids[] = {{ 0xFF00, BLE_UUID_TYPE_BLE }};
    ble_advdata_t advdata = {0};
    advdata.name_type = BLE_ADVDATA_FULL_NAME;
    advdata.flags     = BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE;

    ble_advdata_t srdata = {0};
    srdata.uuids_complete.uuid_cnt = 1;
    srdata.uuids_complete.p_uuids  = adv_uuids;

    ble_gap_adv_data_t adv_enc = {
        .adv_data      = { .p_data = m_adv_buf, .len = sizeof(m_adv_buf) },
        .scan_rsp_data = { .p_data = m_sr_buf,  .len = sizeof(m_sr_buf) }
    };
    APP_ERROR_CHECK(ble_advdata_encode(&advdata, adv_enc.adv_data.p_data, &adv_enc.adv_data.len));
    APP_ERROR_CHECK(ble_advdata_encode(&srdata, adv_enc.scan_rsp_data.p_data, &adv_enc.scan_rsp_data.len));

    ble_gap_adv_params_t adv_params = {0};
    adv_params.properties.type = BLE_GAP_ADV_TYPE_CONNECTABLE_SCANNABLE_UNDIRECTED;
    adv_params.interval        = MSEC_TO_UNITS(400, UNIT_0_625_MS);
    adv_params.primary_phy     = BLE_GAP_PHY_1MBPS;

    APP_ERROR_CHECK(sd_ble_gap_adv_set_configure(&m_adv_handle, &adv_enc, &adv_params));
    APP_ERROR_CHECK(sd_ble_gap_adv_start(m_adv_handle, APP_BLE_CONN_CFG_TAG));
}

int main(void) {
    NRF_P0->DIRSET = (1 << PIN_LED_R) | (1 << PIN_LED_G) | (1 << PIN_LED_B);
    NRF_P0->OUTSET = (1 << PIN_LED_R) | (1 << PIN_LED_G) | (1 << PIN_LED_B);
    NRF_P0->PIN_CNF[PIN_BTN1] = (3 << 2); // Input, pullup
    NRF_P0->PIN_CNF[PIN_BTN2] = (3 << 2); // Input, pullup

    epd_hw_init();
    led_pulse(PIN_LED_G, 60);

    APP_ERROR_CHECK(nrf_pwr_mgmt_init());
    ble_init(); /* Start SoftDevice S112 & 32.768 kHz LFXO before RTC1 */
    APP_ERROR_CHECK(app_timer_init());

    APP_ERROR_CHECK(app_timer_create(&m_sec_timer, APP_TIMER_MODE_REPEATED, sec_timer_handler));
    APP_ERROR_CHECK(app_timer_create(&m_led_timer, APP_TIMER_MODE_REPEATED, led_timer_handler));
    APP_ERROR_CHECK(app_timer_start(m_sec_timer, TICKS_PER_SEC, NULL));
    g_rtc_last_cnt = app_timer_cnt_get();

    sensors_update();
    clock_push_ble();
    g_need_refresh = 1;

    for (;;) {
        if (g_tick_1s_flag) {
            g_tick_1s_flag = 0;
            advance_rtc_ticks(1);
            // Poll buttons (active-low)
            uint8_t b1 = (NRF_P0->IN >> PIN_BTN1) & 1;
            uint8_t b2 = (NRF_P0->IN >> PIN_BTN2) & 1;
            if (g_btn1_prev && !b1) {
                led_pulse(PIN_LED_G, 30);
                g_img_rx_active = 0;
                g_clock_face = (g_clock_face + 1) % FACE_COUNT;
                g_refresh_fast = 0;
                g_need_refresh = 1;
                g_need_push = 1;
            }
            if (g_btn2_prev && !b2) {
                led_pulse(PIN_LED_B, 30);
                g_refresh_fast = 0;
                g_need_refresh = 1;
            }
            g_btn1_prev = b1;
            g_btn2_prev = b2;
        }

        if (g_ota_erase_all) {
            g_ota_erase_all = 0;
            uint32_t need_end = OTA_STAGE_ADDR + ota_total_bytes + 64U;
            if (need_end > OTA_STAGE_ADDR + OTA_MAX_SIZE) need_end = OTA_STAGE_ADDR + OTA_MAX_SIZE;
            while (ota_erased_end < need_end) {
                wait_flash_idle();
                g_flash_busy = 1;
                if (sd_flash_page_erase(ota_erased_end >> 12) == NRF_SUCCESS) {
                    wait_flash_idle();
                    ota_erased_end += 0x1000;
                } else {
                    g_flash_busy = 0;
                    break;
                }
            }
        }
        if (g_ota_page_pending) {
            uint32_t dst = g_ota_write_dst;
            g_ota_page_pending = 0;
            while (dst + 256U > ota_erased_end) {
                wait_flash_idle();
                g_flash_busy = 1;
                if (sd_flash_page_erase(ota_erased_end >> 12) == NRF_SUCCESS) {
                    wait_flash_idle();
                } else {
                    g_flash_busy = 0;
                    break;
                }
                ota_erased_end += 0x1000;
            }
            wait_flash_idle();
            g_flash_busy = 1;
            if (sd_flash_write((uint32_t *)dst, (const uint32_t *)ota_wr_buf, 64) == NRF_SUCCESS) {
                wait_flash_idle();
            } else {
                g_flash_busy = 0;
            }
        }
        if (g_ota_commit && !g_ota_page_pending) {
            g_ota_commit = 0;
            wait_flash_idle();
            const uint8_t *hdr = (const uint8_t *)OTA_STAGE_ADDR;
            if (hdr[0] == 0x70 && hdr[1] == 0x51 && hdr[2] == 0xAA) {
                uint32_t payload = *(const uint32_t *)(OTA_STAGE_ADDR + 4);
                if (payload > 1024 && payload <= (OTA_STAGE_ADDR - OTA_APP_ADDR)) {
                    led_pulse(PIN_LED_B, 80);
                    sd_softdevice_disable();
                    ota_commit_from_ram(payload);
                }
            }
            ota_total_bytes = 0;
        }
        if (g_need_push) {
            g_need_push = 0;
            clock_push_ble();
        }
        if (g_need_refresh && !g_img_rx_active) {
            uint8_t fast = g_refresh_fast;
            g_need_refresh = 0;
            g_refresh_fast = 0;
            sensors_update();
            clock_render_and_refresh(fast);
            clock_push_ble();
        }
        nrf_pwr_mgmt_run();
    }
}
