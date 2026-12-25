// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/*
 * SPEED TEST: joins a saved Wi-Fi profile and measures what the network gives
 * the POOM itself (ping, download, upload) against speed.cloudflare.com over
 * HTTPS. A single ESP32-C5 TLS stream tops out well below a laptop, so the
 * result card is labelled "POOM SPEED", not internet speed.
 *
 * Screens: saved-network picker -> live speedometer (needle, lit arc, big
 * number, rolling throughput graph) -> result card with counting numbers and
 * a five-bar rating that stamps in.
 *
 * Two tasks: the UI task owns the display, buttons and state; a worker task
 * does the blocking network work and only writes the shared progress fields.
 */

#include "menu_speed_test.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "Arduboy2.h"
#include "poom_buz_theme.h"
#include "poom_sbus.h"
#include "poom_ui_menu.h"
#include "poom_wifi_ctrl.h"
#include "poom_wifi_profile_store.h"

#define SPEED_TEST_RESUME_TOPIC "poom/menu/resume"

#ifndef BTN_A
#define BTN_A (0U)
#endif
#ifndef BTN_B
#define BTN_B (1U)
#endif
#ifndef BTN_UP
#define BTN_UP (4U)
#endif
#ifndef BTN_DOWN
#define BTN_DOWN (5U)
#endif
#ifndef BUTTON_SINGLE_CLICK
#define BUTTON_SINGLE_CLICK (4U)
#endif

#define SPEED_TEST_UI_STACK      (4096U)
#define SPEED_TEST_UI_PRIO       (4U)
#define SPEED_TEST_WORK_STACK    (8192U)
#define SPEED_TEST_WORK_PRIO     (5U)
#define SPEED_TEST_FRAME_MS      (50U)

#define SPEED_TEST_URL_PING      "https://speed.cloudflare.com/__down?bytes=0"
#define SPEED_TEST_URL_DOWN      "https://speed.cloudflare.com/__down?bytes=25000000"
#define SPEED_TEST_URL_UP        "https://speed.cloudflare.com/__up"
#define SPEED_TEST_UP_TOTAL      (20000000)
#define SPEED_TEST_CHUNK         (4096)
#define SPEED_TEST_HTTP_TIMEOUT  (6000)

#define SPEED_TEST_JOIN_MS       (20000)
#define SPEED_TEST_PINGS         (5U)
#define SPEED_TEST_DOWN_US       (10000000LL)
#define SPEED_TEST_UP_US         (8000000LL)
#define SPEED_TEST_SAMPLE_US     (200000LL)
#define SPEED_TEST_RAMP_US       (1000000LL)
#define SPEED_TEST_SAMPLES_MAX   (60U)

#define SPEED_TEST_GAUGE_MAX     (100.0f)
#define SPEED_TEST_PI            (3.14159265f)

/* Wi-Fi disconnect reasons (wifi_err_reason_t values, kept numeric so the
 * file does not depend on enum names that move between IDF versions). */
#define SPEED_TEST_REASON_4WAY_TIMEOUT   (15)
#define SPEED_TEST_REASON_NO_AP          (201)
#define SPEED_TEST_REASON_AUTH_FAIL      (202)
#define SPEED_TEST_REASON_HS_TIMEOUT     (204)
#define SPEED_TEST_REASON_NO_AP_SECURITY (210)

typedef struct
{
    uint8_t button;
    uint8_t event;
    uint32_t ts_ms;
} speed_test_button_msg_t;

typedef enum
{
    SPEED_UI_PICK = 0,
    SPEED_UI_EMPTY,
    SPEED_UI_RUN,
    SPEED_UI_RESULT,
    SPEED_UI_ERROR,
} speed_test_ui_t;

typedef enum
{
    SPEED_PH_CONNECT = 0,
    SPEED_PH_PING,
    SPEED_PH_DOWN,
    SPEED_PH_UP,
    SPEED_PH_DONE,
} speed_test_phase_t;

typedef enum
{
    SPEED_ERR_NONE = 0,
    SPEED_ERR_JOIN,
    SPEED_ERR_PASS,
    SPEED_ERR_NO_AP,
    SPEED_ERR_NET,
    SPEED_ERR_DOWN,
    SPEED_ERR_MEM,
    SPEED_ERR_CANCEL,
} speed_test_err_t;

typedef struct
{
    volatile uint8_t phase;
    volatile uint8_t error;
    volatile bool finished;
    volatile float live;              /* Mbps, or ms during the ping step */
    volatile uint16_t sample_count;
    float samples[SPEED_TEST_SAMPLES_MAX];
    float down_mbps;
    float up_mbps;                    /* < 0 when the upload failed */
    uint32_t ping_ms;
    uint32_t jitter_ms;
    int8_t rssi;
    uint8_t channel;
} speed_test_run_t;

static char s_sbus_user[] = "menu_speed_test";
static volatile bool s_active = false;
static volatile bool s_exit_requested = false;
static volatile bool s_cancel = false;
static volatile bool s_worker_running = false;
static volatile uint8_t s_pending_button = 0xFFU;
static bool s_buttons_subscribed = false;
static TaskHandle_t s_ui_task = NULL;

static poom_wifi_profile_t *s_profiles = NULL;
static uint16_t s_profile_count = 0U;
static const char *s_labels[POOM_WIFI_PROFILE_MAX];
static size_t s_selected = 0U;

static char s_ssid[POOM_WIFI_PROFILE_SSID_CAP];
static char s_pass[POOM_WIFI_PROFILE_PASS_CAP];
static char s_joined_ssid[POOM_WIFI_PROFILE_SSID_CAP];
static bool s_joined = false;

static volatile int32_t s_disc_reason = 0;
static volatile bool s_disc_seen = false;

static speed_test_run_t s_run;
static speed_test_ui_t s_ui = SPEED_UI_PICK;
static float s_needle = 0.0f;
static int64_t s_result_t0 = 0;
static bool s_chimed = false;
static uint32_t s_frame = 0U;

/* =========================================================================
 * Small helpers
 * ========================================================================= */

static int64_t speed_now_us_(void)
{
    return esp_timer_get_time();
}

static float speed_clampf_(float v, float lo, float hi)
{
    if(v < lo)
    {
        return lo;
    }
    if(v > hi)
    {
        return hi;
    }
    return v;
}

static void speed_wipe_(void *p, size_t n)
{
    volatile unsigned char *bytes = (volatile unsigned char *)p;
    for(size_t i = 0U; i < n; i++)
    {
        bytes[i] = 0U;
    }
}

/* Formats a speed as "23.4", "9.8" or "120". "--" when unknown. */
static void speed_fmt_mbps_(char *out, size_t out_len, float v)
{
    if(v < 0.0f)
    {
        (void)snprintf(out, out_len, "--");
        return;
    }
    v = speed_clampf_(v, 0.0f, 999.0f);
    if(v < 100.0f)
    {
        const unsigned tenths = (unsigned)(v * 10.0f + 0.5f);
        (void)snprintf(out, out_len, "%u.%u", tenths / 10U, tenths % 10U);
    }
    else
    {
        (void)snprintf(out, out_len, "%u", (unsigned)(v + 0.5f));
    }
}

static float speed_mbps_(int64_t bytes, int64_t us)
{
    if(us <= 0)
    {
        return 0.0f;
    }
    /* bits per microsecond == megabits per second */
    return (float)((double)bytes * 8.0 / (double)us);
}

static void speed_push_sample_(float v)
{
    const uint16_t n = s_run.sample_count;
    if(n < SPEED_TEST_SAMPLES_MAX)
    {
        s_run.samples[n] = v;
        s_run.sample_count = (uint16_t)(n + 1U);
    }
}

static void speed_reset_samples_(void)
{
    s_run.sample_count = 0U;
    s_run.live = 0.0f;
}

/* =========================================================================
 * Wi-Fi
 * ========================================================================= */

static void speed_wifi_evt_(const poom_wifi_ctrl_evt_info_t *info, void *user_ctx)
{
    (void)user_ctx;
    if((info != NULL) && (info->evt == POOM_WIFI_CTRL_EVT_STA_DISCONNECTED))
    {
        s_disc_reason = info->reason;
        s_disc_seen = true;
    }
}

static esp_err_t speed_wifi_begin_connect_(void)
{
    wifi_config_t cfg;
    esp_err_t err;
    const size_t ssid_len = strnlen(s_ssid, 32U);
    const size_t pass_len = strnlen(s_pass, 63U);

    err = poom_wifi_ctrl_init_sta();
    if(err != ESP_OK)
    {
        return err;
    }
    /* Power save off: the modem sleeping between beacons costs throughput. */
    (void)esp_wifi_set_ps(WIFI_PS_NONE);

    (void)memset(&cfg, 0, sizeof(cfg));
    (void)memcpy(cfg.sta.ssid, s_ssid, ssid_len);
    if(pass_len > 0U)
    {
        (void)memcpy(cfg.sta.password, s_pass, pass_len);
    }
    /* Open profiles need an open threshold, the shared helper assumes WPA2. */
    cfg.sta.threshold.authmode = (pass_len > 0U) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    speed_wipe_(&cfg, sizeof(cfg));
    if(err != ESP_OK)
    {
        return err;
    }
    (void)esp_wifi_disconnect();
    return esp_wifi_connect();
}

static speed_test_err_t speed_wifi_join_(void)
{
    if(s_joined && poom_wifi_ctrl_sta_has_ip() && (strcmp(s_joined_ssid, s_ssid) == 0))
    {
        return SPEED_ERR_NONE;
    }

    s_joined = false;
    /* Start from a clean driver: another app may have left AP or sniffer mode. */
    (void)poom_wifi_ctrl_deinit();
    if(poom_wifi_ctrl_register_cb(speed_wifi_evt_, NULL) != ESP_OK)
    {
        return SPEED_ERR_JOIN;
    }

    s_disc_seen = false;
    s_disc_reason = 0;
    if(speed_wifi_begin_connect_() != ESP_OK)
    {
        return SPEED_ERR_JOIN;
    }

    const int64_t start = speed_now_us_();
    int64_t retry_at = 0;
    unsigned auth_fails = 0U;
    unsigned no_ap = 0U;

    while(!poom_wifi_ctrl_sta_has_ip())
    {
        if(s_cancel)
        {
            return SPEED_ERR_CANCEL;
        }
        const int64_t now = speed_now_us_();
        if((now - start) >= ((int64_t)SPEED_TEST_JOIN_MS * 1000LL))
        {
            if(auth_fails > 0U)
            {
                return SPEED_ERR_PASS;
            }
            return (no_ap > 0U) ? SPEED_ERR_NO_AP : SPEED_ERR_JOIN;
        }
        if(s_disc_seen)
        {
            const int32_t reason = s_disc_reason;
            s_disc_seen = false;
            if((reason == SPEED_TEST_REASON_AUTH_FAIL) ||
               (reason == SPEED_TEST_REASON_4WAY_TIMEOUT) ||
               (reason == SPEED_TEST_REASON_HS_TIMEOUT))
            {
                auth_fails++;
                if(auth_fails >= 2U)
                {
                    return SPEED_ERR_PASS;
                }
            }
            else if((reason == SPEED_TEST_REASON_NO_AP) ||
                    (reason == SPEED_TEST_REASON_NO_AP_SECURITY))
            {
                no_ap++;
            }
            retry_at = now + 1500000LL;
        }
        if((retry_at != 0) && (now >= retry_at))
        {
            retry_at = 0;
            (void)esp_wifi_connect();
        }
        vTaskDelay(pdMS_TO_TICKS(100U));
    }

    wifi_ap_record_t ap;
    (void)memset(&ap, 0, sizeof(ap));
    if(esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
    {
        s_run.rssi = ap.rssi;
        s_run.channel = ap.primary;
    }
    (void)snprintf(s_joined_ssid, sizeof(s_joined_ssid), "%.32s", s_ssid);
    s_joined = true;
    /* Give DHCP's DNS servers a moment to settle before the first lookup. */
    vTaskDelay(pdMS_TO_TICKS(300U));
    return SPEED_ERR_NONE;
}

/* =========================================================================
 * Measurements
 * ========================================================================= */

static esp_http_client_handle_t speed_http_new_(const char *url, esp_http_client_method_t method)
{
    const esp_http_client_config_t config = {
        .url = url,
        .method = method,
        .timeout_ms = SPEED_TEST_HTTP_TIMEOUT,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .user_agent = "POOM-SpeedTest/1.0",
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    return esp_http_client_init(&config);
}

/* Latency: one warm-up request opens TLS, then each request on the same
 * kept-alive connection costs one round trip plus a tiny server reply. */
static bool speed_measure_ping_(void)
{
    uint32_t times[SPEED_TEST_PINGS];
    unsigned got = 0U;
    bool ok = false;

    s_run.phase = SPEED_PH_PING;
    speed_reset_samples_();

    esp_http_client_handle_t h = speed_http_new_(SPEED_TEST_URL_PING, HTTP_METHOD_GET);
    if(h == NULL)
    {
        return false;
    }
    if((esp_http_client_perform(h) != ESP_OK) || (esp_http_client_get_status_code(h) != 200))
    {
        goto end;
    }

    for(unsigned i = 0U; i < SPEED_TEST_PINGS; i++)
    {
        if(s_cancel)
        {
            goto end;
        }
        const int64_t t0 = speed_now_us_();
        const esp_err_t err = esp_http_client_perform(h);
        const int64_t dt = speed_now_us_() - t0;
        if((err != ESP_OK) || (esp_http_client_get_status_code(h) != 200))
        {
            continue;
        }
        const uint32_t ms = (uint32_t)((dt + 500LL) / 1000LL);
        times[got++] = ms;
        s_run.live = (float)ms;
        speed_push_sample_((float)ms);
        vTaskDelay(pdMS_TO_TICKS(150U));
    }

    if(got > 0U)
    {
        uint32_t best = times[0];
        uint32_t jitter_sum = 0U;
        for(unsigned i = 0U; i < got; i++)
        {
            if(times[i] < best)
            {
                best = times[i];
            }
            if(i > 0U)
            {
                jitter_sum += (times[i] > times[i - 1U]) ? (times[i] - times[i - 1U]) : (times[i - 1U] - times[i]);
            }
        }
        s_run.ping_ms = best;
        s_run.jitter_ms = (got > 1U) ? (jitter_sum / (uint32_t)(got - 1U)) : 0U;
        ok = true;
    }

end:
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return ok;
}

/* Shared sampler for both directions. Updates the live value and graph every
 * SPEED_TEST_SAMPLE_US and remembers the byte count once the ramp-up second
 * has passed, so TCP slow start does not drag the final figure down. */
typedef struct
{
    int64_t t_start;
    int64_t t_sample;
    int64_t t_mark;
    int64_t bytes;
    int64_t bytes_sample;
    int64_t bytes_mark;
    bool marked;
} speed_meter_t;

static void speed_meter_start_(speed_meter_t *m)
{
    (void)memset(m, 0, sizeof(*m));
    m->t_start = speed_now_us_();
    m->t_sample = m->t_start;
}

static void speed_meter_add_(speed_meter_t *m, int64_t n)
{
    const int64_t now = speed_now_us_();
    m->bytes += n;
    if((now - m->t_sample) >= SPEED_TEST_SAMPLE_US)
    {
        const float v = speed_mbps_(m->bytes - m->bytes_sample, now - m->t_sample);
        s_run.live = v;
        speed_push_sample_(v);
        m->bytes_sample = m->bytes;
        m->t_sample = now;
    }
    if(!m->marked && ((now - m->t_start) >= SPEED_TEST_RAMP_US))
    {
        m->marked = true;
        m->t_mark = now;
        m->bytes_mark = m->bytes;
    }
}

static float speed_meter_result_(const speed_meter_t *m)
{
    const int64_t now = speed_now_us_();
    if(m->marked && ((now - m->t_mark) >= SPEED_TEST_RAMP_US))
    {
        return speed_mbps_(m->bytes - m->bytes_mark, now - m->t_mark);
    }
    return speed_mbps_(m->bytes, now - m->t_start);
}

static bool speed_measure_down_(char *buf)
{
    speed_meter_t m;
    bool ok = false;

    s_run.phase = SPEED_PH_DOWN;
    speed_reset_samples_();

    esp_http_client_handle_t h = speed_http_new_(SPEED_TEST_URL_DOWN, HTTP_METHOD_GET);
    if(h == NULL)
    {
        return false;
    }
    if(esp_http_client_open(h, 0) != ESP_OK)
    {
        goto end;
    }
    if((esp_http_client_fetch_headers(h) < 0) || (esp_http_client_get_status_code(h) != 200))
    {
        goto end;
    }

    speed_meter_start_(&m);
    while(!s_cancel && ((speed_now_us_() - m.t_start) < SPEED_TEST_DOWN_US))
    {
        const int n = esp_http_client_read(h, buf, SPEED_TEST_CHUNK);
        if(n <= 0)
        {
            break;
        }
        speed_meter_add_(&m, n);
    }
    if(!s_cancel && (m.bytes > 65536))
    {
        s_run.down_mbps = speed_meter_result_(&m);
        ok = true;
    }

end:
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return ok;
}

static bool speed_measure_up_(char *buf)
{
    speed_meter_t m;
    bool ok = false;

    s_run.phase = SPEED_PH_UP;
    speed_reset_samples_();
    (void)memset(buf, 0x5A, SPEED_TEST_CHUNK);

    esp_http_client_handle_t h = speed_http_new_(SPEED_TEST_URL_UP, HTTP_METHOD_POST);
    if(h == NULL)
    {
        return false;
    }
    (void)esp_http_client_set_header(h, "Content-Type", "application/octet-stream");
    if(esp_http_client_open(h, SPEED_TEST_UP_TOTAL) != ESP_OK)
    {
        goto end;
    }

    speed_meter_start_(&m);
    while(!s_cancel && (m.bytes < (int64_t)SPEED_TEST_UP_TOTAL) &&
          ((speed_now_us_() - m.t_start) < SPEED_TEST_UP_US))
    {
        int len = SPEED_TEST_CHUNK;
        const int64_t left = (int64_t)SPEED_TEST_UP_TOTAL - m.bytes;
        if(left < (int64_t)len)
        {
            len = (int)left;
        }
        const int n = esp_http_client_write(h, buf, len);
        if(n <= 0)
        {
            break;
        }
        speed_meter_add_(&m, n);
    }
    if(!s_cancel && (m.bytes > 65536))
    {
        s_run.up_mbps = speed_meter_result_(&m);
        ok = true;
        if(m.bytes >= (int64_t)SPEED_TEST_UP_TOTAL)
        {
            /* Whole body sent: read the reply so the server ends cleanly. */
            (void)esp_http_client_fetch_headers(h);
        }
    }

end:
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return ok;
}

static void speed_worker_task_(void *arg)
{
    (void)arg;
    speed_test_err_t err = SPEED_ERR_NONE;
    char *buf = malloc(SPEED_TEST_CHUNK);

    if(buf == NULL)
    {
        err = SPEED_ERR_MEM;
        goto done;
    }

    s_run.phase = SPEED_PH_CONNECT;
    err = speed_wifi_join_();
    if(err != SPEED_ERR_NONE)
    {
        goto done;
    }

    if(!speed_measure_ping_())
    {
        err = s_cancel ? SPEED_ERR_CANCEL : SPEED_ERR_NET;
        goto done;
    }
    if(!speed_measure_down_(buf))
    {
        err = s_cancel ? SPEED_ERR_CANCEL : SPEED_ERR_DOWN;
        goto done;
    }
    if(!speed_measure_up_(buf))
    {
        if(s_cancel)
        {
            err = SPEED_ERR_CANCEL;
            goto done;
        }
        s_run.up_mbps = -1.0f; /* show "--" but keep the download result */
    }

done:
    free(buf);
    s_run.error = (uint8_t)err;
    s_run.phase = SPEED_PH_DONE;
    s_run.finished = true;
    s_worker_running = false;
    vTaskDelete(NULL);
}

static void speed_start_run_(void)
{
    if(s_worker_running || (s_profiles == NULL) || (s_selected >= s_profile_count))
    {
        return;
    }
    (void)snprintf(s_ssid, sizeof(s_ssid), "%.32s", s_profiles[s_selected].ssid);
    (void)snprintf(s_pass, sizeof(s_pass), "%.63s", s_profiles[s_selected].pass);

    const int8_t rssi = s_run.rssi;
    const uint8_t channel = s_run.channel;
    (void)memset(&s_run, 0, sizeof(s_run));
    if(s_joined && (strcmp(s_joined_ssid, s_ssid) == 0))
    {
        s_run.rssi = rssi;
        s_run.channel = channel;
    }
    s_run.phase = SPEED_PH_CONNECT;
    s_cancel = false;
    s_needle = 0.0f;
    s_chimed = false;
    s_worker_running = true;
    if(xTaskCreate(speed_worker_task_, "speed_test_net", SPEED_TEST_WORK_STACK, NULL,
                   SPEED_TEST_WORK_PRIO, NULL) != pdPASS)
    {
        s_worker_running = false;
        s_run.error = (uint8_t)SPEED_ERR_MEM;
        s_run.finished = true;
    }
    s_ui = SPEED_UI_RUN;
}

/* =========================================================================
 * Drawing
 * ========================================================================= */

static void speed_big_text_(int16_t x, int16_t y, const char *s)
{
    poom_arduboy_set_text_size(2);
    poom_arduboy_set_cursor(x, y);
    (void)poom_arduboy_print(s);
    poom_arduboy_set_text_size(1);
}

static void speed_text_(int16_t x, int16_t y, const char *s)
{
    poom_arduboy_set_text_size(1);
    poom_arduboy_set_cursor(x, y);
    (void)poom_arduboy_print(s);
}

static void speed_arrow_(int16_t x, int16_t y, bool down)
{
    /* 7 px wide, 8 px tall arrow with a stem */
    if(down)
    {
        poom_arduboy_fill_rect((int16_t)(x + 2), y, 3, 4, WHITE);
        poom_arduboy_fill_triangle(x, (int16_t)(y + 4), (int16_t)(x + 6), (int16_t)(y + 4),
                                   (int16_t)(x + 3), (int16_t)(y + 7), WHITE);
    }
    else
    {
        poom_arduboy_fill_triangle(x, (int16_t)(y + 3), (int16_t)(x + 6), (int16_t)(y + 3),
                                   (int16_t)(x + 3), y, WHITE);
        poom_arduboy_fill_rect((int16_t)(x + 2), (int16_t)(y + 4), 3, 4, WHITE);
    }
}

/* Inverted title band with step pips (ping, down, up) on the right. */
static void speed_header_(const char *title, uint8_t phase)
{
    speed_text_(2, 1, title);
    for(uint8_t i = 0U; i < 3U; i++)
    {
        const int16_t px = (int16_t)(106 + i * 7);
        const uint8_t step = (uint8_t)(SPEED_PH_PING + i);
        if(phase > step)
        {
            poom_arduboy_fill_rect(px, 2, 5, 5, WHITE);
        }
        else if((phase == step) && ((s_frame / 4U) % 2U == 0U))
        {
            poom_arduboy_fill_rect(px, 2, 5, 5, WHITE);
        }
        else
        {
            poom_arduboy_draw_rect(px, 2, 5, 5, WHITE);
        }
    }
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 9, INVERT);
}

static float speed_gauge_frac_(float mbps)
{
    return sqrtf(speed_clampf_(mbps, 0.0f, SPEED_TEST_GAUGE_MAX) / SPEED_TEST_GAUGE_MAX);
}

/* Half-dial speedometer. frac 0 = needle hard left, 1 = hard right. */
static void speed_draw_gauge_(int16_t cx, int16_t cy, int16_t r, float frac)
{
    static const float ticks[] = {0.0f, 1.0f, 5.0f, 10.0f, 25.0f, 50.0f, 100.0f};
    const float needle_a = SPEED_TEST_PI * (1.0f - speed_clampf_(frac, 0.0f, 1.0f));

    /* Outer rim plus a lit band that fills up to the needle. */
    for(int deg = 0; deg <= 180; deg += 2)
    {
        const float a = (float)deg * SPEED_TEST_PI / 180.0f;
        const float c = cosf(a);
        const float s = sinf(a);
        poom_arduboy_draw_pixel((int16_t)(cx + lroundf((float)r * c)),
                                (int16_t)(cy - lroundf((float)r * s)), WHITE);
        if(a >= needle_a)
        {
            for(int16_t k = 2; k <= 4; k++)
            {
                poom_arduboy_draw_pixel((int16_t)(cx + lroundf((float)(r - k) * c)),
                                        (int16_t)(cy - lroundf((float)(r - k) * s)), WHITE);
            }
        }
        else if((deg % 6) == 0)
        {
            poom_arduboy_draw_pixel((int16_t)(cx + lroundf((float)(r - 3) * c)),
                                    (int16_t)(cy - lroundf((float)(r - 3) * s)), WHITE);
        }
    }

    /* Ticks at 0, 1, 5, 10, 25, 50 and 100 Mbps poke out past the rim. */
    for(size_t i = 0U; i < (sizeof(ticks) / sizeof(ticks[0])); i++)
    {
        const float a = SPEED_TEST_PI * (1.0f - speed_gauge_frac_(ticks[i]));
        const float c = cosf(a);
        const float s = sinf(a);
        poom_arduboy_draw_line((int16_t)(cx + lroundf((float)(r + 1) * c)),
                               (int16_t)(cy - lroundf((float)(r + 1) * s)),
                               (int16_t)(cx + lroundf((float)(r + 3) * c)),
                               (int16_t)(cy - lroundf((float)(r + 3) * s)), WHITE);
    }

    /* Needle: two lines for weight, then a hub. */
    const float c = cosf(needle_a);
    const float s = sinf(needle_a);
    const int16_t tx = (int16_t)(cx + lroundf((float)(r - 6) * c));
    const int16_t ty = (int16_t)(cy - lroundf((float)(r - 6) * s));
    const int16_t ox = (int16_t)lroundf(s);
    const int16_t oy = (int16_t)lroundf(c);
    poom_arduboy_draw_line(cx, cy, tx, ty, WHITE);
    poom_arduboy_draw_line((int16_t)(cx + ox), (int16_t)(cy + oy), tx, ty, WHITE);
    poom_arduboy_draw_circle(cx, cy, 3, WHITE);
    poom_arduboy_draw_circle(cx, cy, 2, WHITE);
    poom_arduboy_fill_rect((int16_t)(cx - 1), (int16_t)(cy - 1), 3, 3, WHITE);
    poom_arduboy_draw_pixel(cx, cy, BLACK);

    poom_arduboy_draw_tiny_text((int16_t)(cx - r - 2), (int16_t)(cy + 3), "0", WHITE);
    poom_arduboy_draw_tiny_text((int16_t)(cx + r - 9), (int16_t)(cy + 3), "100", WHITE);
}

/* Rolling throughput graph; the bars march left to right as time runs out. */
static void speed_draw_graph_(int16_t x, int16_t y, int16_t w, int16_t h, bool dots)
{
    const uint16_t n = s_run.sample_count;
    float peak = 1.0f;

    poom_arduboy_draw_rect(x, y, w, h, WHITE);
    for(uint16_t i = 0U; i < n; i++)
    {
        if(s_run.samples[i] > peak)
        {
            peak = s_run.samples[i];
        }
    }
    peak *= 1.15f;

    const int16_t inner_h = (int16_t)(h - 3);
    const int16_t max_cols = (int16_t)(w - 2);
    for(uint16_t i = 0U; (i < n) && ((int16_t)i < max_cols); i++)
    {
        int16_t bar = (int16_t)lroundf((s_run.samples[i] / peak) * (float)inner_h);
        if(bar < 1)
        {
            bar = 1;
        }
        const int16_t bx = (int16_t)(x + 1 + (int16_t)i * (dots ? 10 : 1));
        if(bx >= (int16_t)(x + w - 1))
        {
            break;
        }
        if(dots)
        {
            poom_arduboy_fill_rect(bx, (int16_t)(y + h - 2 - bar), 6, bar, WHITE);
        }
        else
        {
            poom_arduboy_draw_fast_vline(bx, (int16_t)(y + h - 1 - bar), bar, WHITE);
        }
    }

    /* Blinking scan head at the next column while a step is running. */
    if(!dots && (n < (uint16_t)max_cols) && ((s_frame / 3U) % 2U == 0U))
    {
        poom_arduboy_draw_fast_vline((int16_t)(x + 1 + (int16_t)n), (int16_t)(y + 1), (int16_t)(h - 2), WHITE);
    }
}

static void speed_draw_wifi_icon_(int16_t cx, int16_t cy, unsigned arcs)
{
    poom_arduboy_fill_rect((int16_t)(cx - 1), (int16_t)(cy - 1), 3, 3, WHITE);
    for(unsigned k = 1U; k <= arcs; k++)
    {
        const float r = (float)(k * 5U);
        for(int deg = 40; deg <= 140; deg += 4)
        {
            const float a = (float)deg * SPEED_TEST_PI / 180.0f;
            poom_arduboy_draw_pixel((int16_t)(cx + lroundf(r * cosf(a))),
                                    (int16_t)(cy - lroundf(r * sinf(a))), WHITE);
        }
    }
}

static void speed_draw_run_(void)
{
    const uint8_t phase = s_run.phase;
    const float t = (float)s_frame * ((float)SPEED_TEST_FRAME_MS / 1000.0f);
    float target;
    char num[24];

    poom_arduboy_clear();

    if(s_cancel)
    {
        speed_header_("STOPPING", phase);
    }
    else if(phase == SPEED_PH_CONNECT)
    {
        speed_header_("CONNECTING", phase);
    }
    else if(phase == SPEED_PH_PING)
    {
        speed_header_("PING", phase);
    }
    else if(phase == SPEED_PH_DOWN)
    {
        speed_header_("DOWNLOAD", phase);
    }
    else
    {
        speed_header_("UPLOAD", phase);
    }

    /* Needle: revs gently while joining and pinging, tracks the live speed
     * while data flows, and always eases so it swings instead of jumping. */
    if((phase == SPEED_PH_DOWN) || (phase == SPEED_PH_UP))
    {
        target = speed_gauge_frac_(s_run.live);
        target += 0.01f * sinf(t * 23.0f); /* a little needle shiver */
    }
    else
    {
        target = 0.18f + 0.14f * (0.5f + 0.5f * sinf(t * 4.0f));
    }
    s_needle += (target - s_needle) * 0.22f;
    speed_draw_gauge_(31, 55, 27, s_needle);

    if(phase == SPEED_PH_CONNECT)
    {
        char ssid[12];
        (void)snprintf(ssid, sizeof(ssid), "%.10s", s_ssid);
        speed_draw_wifi_icon_(96, 32, (s_frame / 6U) % 4U);
        speed_text_((int16_t)(96 - (int16_t)strlen(ssid) * 3), 42, ssid);
        poom_arduboy_draw_tiny_text(80, 54, "JOINING", WHITE);
        return;
    }

    {
        char net[12];
        (void)snprintf(net, sizeof(net), "%.10s", s_ssid);
        speed_text_(2, 12, net);
    }

    if(phase == SPEED_PH_PING)
    {
        if(s_run.sample_count > 0U)
        {
            (void)snprintf(num, sizeof(num), "%u", (unsigned)(s_run.live + 0.5f));
        }
        else
        {
            (void)snprintf(num, sizeof(num), "..");
        }
    }
    else
    {
        speed_fmt_mbps_(num, sizeof(num), s_run.live);
    }
    const int16_t w = (int16_t)(strlen(num) * 12U);
    speed_big_text_((int16_t)(126 - w), 12, num);

    if(phase == SPEED_PH_PING)
    {
        poom_arduboy_draw_tiny_text(103, 30, "MS", WHITE);
        poom_arduboy_draw_tiny_text(67, 30, "LATENCY", WHITE);
        speed_draw_graph_(65, 38, 63, 26, true);
    }
    else
    {
        poom_arduboy_draw_tiny_text(111, 30, "MBPS", WHITE);
        speed_arrow_(67, 29, phase == SPEED_PH_DOWN);
        poom_arduboy_draw_tiny_text(77, 30, (phase == SPEED_PH_DOWN) ? "DOWN" : "UP", WHITE);
        speed_draw_graph_(65, 38, 63, 26, false);
    }
}

static uint8_t speed_rating_bars_(float down)
{
    if(down >= 20.0f)
    {
        return 5U;
    }
    if(down >= 10.0f)
    {
        return 4U;
    }
    if(down >= 5.0f)
    {
        return 3U;
    }
    if(down >= 2.0f)
    {
        return 2U;
    }
    return 1U;
}

static const char *speed_rating_word_(uint8_t bars)
{
    static const char *const words[] = {"SLOW", "SLOW", "OK", "GOOD", "FAST", "TURBO"};
    return words[(bars <= 5U) ? bars : 5U];
}

static void speed_play_chime_(uint8_t bars)
{
    poom_buz_theme_event_t notes[4] = {
        {1047U, 70U}, {1319U, 70U}, {1568U, 90U}, {2093U, 160U},
    };
    const size_t count = (bars >= 4U) ? 4U : 3U;
    poom_buz_theme_stop();
    (void)poom_buz_theme_play_events(notes, count, 15U);
}

static void speed_draw_result_(void)
{
    const int64_t ms = (speed_now_us_() - s_result_t0) / 1000LL;
    const float p = speed_clampf_((float)ms / 900.0f, 0.0f, 1.0f);
    const float ease = 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p);
    const uint8_t bars = speed_rating_bars_(s_run.down_mbps);
    char num[24];
    char line[40];

    poom_arduboy_clear();
    speed_text_(2, 1, "POOM SPEED");
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 9, INVERT);

    /* Download and upload count up from zero. */
    speed_arrow_(1, 15, true);
    speed_fmt_mbps_(num, sizeof(num), s_run.down_mbps * ease);
    speed_big_text_(11, 12, num);
    poom_arduboy_draw_tiny_text(62, 14, "MBPS", WHITE);
    poom_arduboy_draw_tiny_text(62, 21, "DOWN", WHITE);

    speed_arrow_(1, 33, false);
    speed_fmt_mbps_(num, sizeof(num), (s_run.up_mbps < 0.0f) ? -1.0f : (s_run.up_mbps * ease));
    speed_big_text_(11, 30, num);
    poom_arduboy_draw_tiny_text(62, 32, "MBPS", WHITE);
    poom_arduboy_draw_tiny_text(62, 39, "UP", WHITE);

    /* Rating: bars rise one by one after the count, then the panel flashes. */
    int64_t shown = (ms - 900LL) / 130LL;
    if(shown < 0)
    {
        shown = 0;
    }
    if(shown > (int64_t)bars)
    {
        shown = (int64_t)bars;
    }
    for(uint8_t i = 0U; i < 5U; i++)
    {
        const int16_t bh = (int16_t)(5 + i * 5);
        const int16_t bx = (int16_t)(88 + i * 8);
        const int16_t by = (int16_t)(36 - bh);
        if((int64_t)i < shown)
        {
            poom_arduboy_fill_rect(bx, by, 6, bh, WHITE);
        }
        else
        {
            poom_arduboy_draw_rect(bx, by, 6, bh, WHITE);
        }
    }
    const int64_t bars_done_ms = 900LL + (int64_t)bars * 130LL;
    if(ms >= bars_done_ms)
    {
        const char *word = speed_rating_word_(bars);
        const int16_t ww = poom_arduboy_tiny_text_width(word);
        poom_arduboy_draw_tiny_text((int16_t)(107 - ww / 2), 39, word, WHITE);
        const int64_t since = ms - bars_done_ms;
        if((since < 600LL) && (((since / 150LL) % 2LL) == 0LL))
        {
            poom_arduboy_fill_rect(85, 10, 43, 36, INVERT);
        }
        if(!s_chimed)
        {
            s_chimed = true;
            speed_play_chime_(bars);
        }
    }

    (void)snprintf(line, sizeof(line), "PING %uMS JIT %uMS",
                   (unsigned)s_run.ping_ms, (unsigned)s_run.jitter_ms);
    poom_arduboy_draw_tiny_text(1, 49, line, WHITE);
    if(s_run.channel != 0U)
    {
        (void)snprintf(line, sizeof(line), "%s %dDBM",
                       (s_run.channel > 14U) ? "5G" : "2.4G", (int)s_run.rssi);
        const int16_t lw = poom_arduboy_tiny_text_width(line);
        poom_arduboy_draw_tiny_text((int16_t)(127 - lw), 49, line, WHITE);
    }

    poom_arduboy_draw_fast_hline(0, 55, ARDUBOY_WIDTH, WHITE);
    poom_arduboy_draw_tiny_text(10, 58, "A:AGAIN", WHITE);
    poom_arduboy_draw_tiny_text(50, 58, "U/D:NET", WHITE);
    poom_arduboy_draw_tiny_text(94, 58, "B:BACK", WHITE);
}

static void speed_frame_(const char *title, const char *a, const char *b)
{
    poom_ui_frame_t frame;
    poom_ui_frame_init(&frame);
    poom_ui_frame_header(&frame, title);
    poom_ui_frame_controls(&frame, NULL, a, b);
    poom_ui_frame_finish(&frame);
}

static void speed_draw_pick_(void)
{
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    const poom_ui_list_t list = {
        .items = s_labels,
        .count = s_profile_count,
        .selected = s_selected,
        .visible_rows = 4U,
    };
    poom_ui_list_draw(&list);
    speed_frame_("SPEED TEST", "TEST", "BACK");
}

static void speed_draw_empty_(void)
{
    poom_arduboy_clear();
    speed_text_(6, 14, "No saved Wi-Fi.");
    speed_text_(6, 26, "Add one in");
    speed_text_(6, 36, "SETTINGS >");
    speed_text_(6, 46, "WIFI PROFILES");
    speed_frame_("SPEED TEST", NULL, "BACK");
}

static void speed_draw_error_(void)
{
    const char *l1 = "Test failed.";
    const char *l2 = "";
    switch((speed_test_err_t)s_run.error)
    {
        case SPEED_ERR_PASS:
            l1 = "Couldn't join.";
            l2 = "Wrong password?";
            break;
        case SPEED_ERR_NO_AP:
            l1 = "Network not";
            l2 = "found nearby.";
            break;
        case SPEED_ERR_JOIN:
            l1 = "Couldn't join";
            l2 = "the network.";
            break;
        case SPEED_ERR_NET:
            l1 = "Joined, but no";
            l2 = "internet reply.";
            break;
        case SPEED_ERR_DOWN:
            l1 = "Download test";
            l2 = "didn't finish.";
            break;
        case SPEED_ERR_MEM:
            l1 = "Out of memory.";
            l2 = "";
            break;
        default:
            break;
    }
    char ssid[22];
    (void)snprintf(ssid, sizeof(ssid), "%.20s", s_ssid);
    poom_arduboy_clear();
    speed_text_(6, 14, l1);
    speed_text_(6, 25, l2);
    speed_text_(6, 40, ssid);
    speed_frame_("SPEED TEST", "RETRY", "BACK");
}

/* =========================================================================
 * Lifecycle
 * ========================================================================= */

static void speed_button_cb_(const poom_sbus_msg_t *msg, void *user_ctx)
{
    speed_test_button_msg_t button_msg;

    (void)user_ctx;
    if((msg == NULL) || (msg->len < sizeof(button_msg)))
    {
        return;
    }
    (void)memcpy(&button_msg, msg->data, sizeof(button_msg));
    if(button_msg.event != BUTTON_SINGLE_CLICK)
    {
        return;
    }
    s_pending_button = button_msg.button;
}

static void speed_profiles_free_(void)
{
    if(s_profiles != NULL)
    {
        speed_wipe_(s_profiles, (size_t)POOM_WIFI_PROFILE_MAX * sizeof(*s_profiles));
        free(s_profiles);
    }
    s_profiles = NULL;
    s_profile_count = 0U;
}

static void speed_profiles_load_(void)
{
    speed_profiles_free_();
    s_profiles = calloc(POOM_WIFI_PROFILE_MAX, sizeof(*s_profiles));
    if(s_profiles == NULL)
    {
        return;
    }
    poom_wifi_profile_store_load(s_profiles, POOM_WIFI_PROFILE_MAX, &s_profile_count);
    if(s_profile_count > POOM_WIFI_PROFILE_MAX)
    {
        s_profile_count = 0U;
    }
    for(uint16_t i = 0U; i < s_profile_count; i++)
    {
        s_profiles[i].ssid[POOM_WIFI_PROFILE_SSID_CAP - 1U] = '\0';
        s_profiles[i].pass[POOM_WIFI_PROFILE_PASS_CAP - 1U] = '\0';
        s_labels[i] = s_profiles[i].ssid;
    }
    if(s_selected >= s_profile_count)
    {
        s_selected = 0U;
    }
}

static void speed_handle_button_(uint8_t button)
{
    switch(s_ui)
    {
        case SPEED_UI_PICK:
            if(button == BTN_B)
            {
                s_exit_requested = true;
            }
            else if(button == BTN_A)
            {
                speed_start_run_();
            }
            else if(button == BTN_UP)
            {
                s_selected = poom_ui_list_step(s_selected, s_profile_count, -1, true);
            }
            else if(button == BTN_DOWN)
            {
                s_selected = poom_ui_list_step(s_selected, s_profile_count, 1, true);
            }
            break;
        case SPEED_UI_EMPTY:
            if(button == BTN_B)
            {
                s_exit_requested = true;
            }
            break;
        case SPEED_UI_RUN:
            if(button == BTN_B)
            {
                s_cancel = true; /* worker notices at its next read or write */
            }
            break;
        case SPEED_UI_RESULT:
        case SPEED_UI_ERROR:
            if(button == BTN_A)
            {
                speed_start_run_();
            }
            else if(button == BTN_B)
            {
                s_exit_requested = true;
            }
            else if((s_ui == SPEED_UI_RESULT) && ((button == BTN_UP) || (button == BTN_DOWN)))
            {
                s_ui = SPEED_UI_PICK; /* pick another saved network */
            }
            break;
        default:
            break;
    }
}

static void speed_cleanup_(void)
{
    s_cancel = true;
    /* The worker stops within one HTTP timeout; wait so it never touches
     * Wi-Fi or freed buffers after the app has gone. */
    for(unsigned i = 0U; s_worker_running && (i < 200U); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100U));
    }
    if(s_buttons_subscribed)
    {
        (void)poom_sbus_unsubscribe_cb("input/button", speed_button_cb_, s_sbus_user);
        s_buttons_subscribed = false;
    }
    if(!s_worker_running)
    {
        (void)poom_wifi_ctrl_deinit(); /* also drops our event callback */
    }
    s_joined = false;
    speed_wipe_(s_pass, sizeof(s_pass));
    speed_profiles_free_();
    s_active = false;
}

static void speed_ui_task_(void *arg)
{
    (void)arg;

    speed_profiles_load_();
    s_ui = (s_profile_count > 0U) ? SPEED_UI_PICK : SPEED_UI_EMPTY;

    while(!s_exit_requested)
    {
        const uint8_t button = s_pending_button;
        if(button != 0xFFU)
        {
            s_pending_button = 0xFFU;
            speed_handle_button_(button);
        }
        if(s_exit_requested)
        {
            break;
        }

        if((s_ui == SPEED_UI_RUN) && s_run.finished && !s_worker_running)
        {
            const speed_test_err_t err = (speed_test_err_t)s_run.error;
            if(err == SPEED_ERR_NONE)
            {
                s_ui = SPEED_UI_RESULT;
                s_result_t0 = speed_now_us_();
            }
            else if(err == SPEED_ERR_CANCEL)
            {
                s_ui = SPEED_UI_PICK;
            }
            else
            {
                s_ui = SPEED_UI_ERROR;
            }
            s_cancel = false;
        }

        switch(s_ui)
        {
            case SPEED_UI_PICK:
                speed_draw_pick_();
                break;
            case SPEED_UI_EMPTY:
                speed_draw_empty_();
                break;
            case SPEED_UI_RUN:
                speed_draw_run_();
                break;
            case SPEED_UI_RESULT:
                speed_draw_result_();
                break;
            default:
                speed_draw_error_();
                break;
        }
        poom_arduboy_display();
        s_frame++;
        vTaskDelay(pdMS_TO_TICKS(SPEED_TEST_FRAME_MS));
    }

    speed_cleanup_();
    s_exit_requested = false;
    s_ui_task = NULL;

    const uint8_t token = 1U;
    (void)poom_sbus_publish(SPEED_TEST_RESUME_TOPIC, &token, sizeof(token), 0);
    vTaskDelete(NULL);
}

void menu_speed_test_show(void)
{
    const uint8_t token = 1U;

    if(s_active || (s_ui_task != NULL))
    {
        return;
    }
    s_active = true;
    s_exit_requested = false;
    s_cancel = false;
    s_pending_button = 0xFFU;
    s_frame = 0U;

    if(!s_buttons_subscribed)
    {
        if(!poom_sbus_subscribe_cb("input/button", speed_button_cb_, s_sbus_user))
        {
            s_active = false;
            (void)poom_sbus_publish(SPEED_TEST_RESUME_TOPIC, &token, sizeof(token), 0);
            return;
        }
        s_buttons_subscribed = true;
    }

    if(xTaskCreate(speed_ui_task_, "speed_test_ui", SPEED_TEST_UI_STACK, NULL,
                   SPEED_TEST_UI_PRIO, &s_ui_task) != pdPASS)
    {
        s_ui_task = NULL;
        (void)poom_sbus_unsubscribe_cb("input/button", speed_button_cb_, s_sbus_user);
        s_buttons_subscribed = false;
        s_active = false;
        (void)poom_sbus_publish(SPEED_TEST_RESUME_TOPIC, &token, sizeof(token), 0);
    }
}
