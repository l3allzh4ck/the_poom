// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/*
 * SPEED TEST v1.3.0: joins a saved Wi-Fi profile and measures what the
 * network gives the POOM itself, laid out like the classic web speed tests:
 *
 *   pick network -> connect + look up ISP and server -> GO screen
 *   -> live run (PING / DOWN / UP row on top, big dial with a filling arc,
 *      live number under the hub) -> results (download and upload with their
 *      graphs, ping idle / under download / under upload, jitter), and a
 *      details page (ISP, server, Wi-Fi, signal).
 *
 * Everything runs against speed.cloudflare.com over HTTPS: /meta for the ISP
 * and server, __down for ping and download, __up for upload. While data
 * flows a second connection keeps pinging, which gives "loaded latency"
 * (how much ping grows when the link is busy). One TCP connection over a
 * long path is held back by its window, so download and upload each add
 * connections one at a time (up to 8, fewer if the build has few sockets)
 * until the total stops climbing. The ESP32-C5 still tops out below a laptop
 * over the air, so the results say POOM speed.
 *
 * HTTPS certificate checks need the right date, and the POOM has no
 * battery-backed clock, so after joining the clock is set over NTP, or from
 * a server's Date header when NTP is blocked. If the server still can't be
 * The firmware's certificate bundle may not hold the root that Cloudflare's
 * certificate chains to (seen as mbedTLS -0x3000 from the bundle's verify
 * callback), so on that failure the app retries with its own short list of
 * the public roots Cloudflare uses (menu_speed_test_roots.h). If it still
 * can't be reached, the error screen says which step failed (DNS, clock, certificate,
 * timeout, HTTP status) and shows the IP, gateway and DNS server.
 *
 * Two tasks: the UI task owns the display, buttons and state; worker tasks
 * do the blocking network work and only write the shared progress fields.
 */

#include "menu_speed_test.h"
#include "menu_speed_test_roots.h"

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_tls_errors.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "Arduboy2.h"
#include "mbedtls/x509.h"
#include "poom_buz_theme.h"
#include "poom_game_store.h"
#include "poom_sbus.h"
#include "poom_ui_menu.h"
#include "poom_wifi_ctrl.h"
#include "poom_wifi_profile_store.h"

#define SPEED_TEST_RESUME_TOPIC "poom/menu/resume"

/* Debug build: everything the test does is printed on the serial port. */
static const char *const SPEED_TAG = "speedtest";

static void speed_log_heap_(const char *where)
{
    ESP_LOGW(SPEED_TAG, "[%s] heap internal free=%u largest=%u, psram free=%u largest=%u", where,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

#ifndef BTN_A
#define BTN_A (0U)
#endif
#ifndef BTN_B
#define BTN_B (1U)
#endif
#ifndef BTN_LEFT
#define BTN_LEFT (2U)
#endif
#ifndef BTN_RIGHT
#define BTN_RIGHT (3U)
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
#define SPEED_TEST_PROBE_STACK   (7168U)
#define SPEED_TEST_PROBE_PRIO    (5U)
#define SPEED_TEST_FRAME_MS      (50U)

#define SPEED_TEST_URL_META      "https://speed.cloudflare.com/meta"
#define SPEED_TEST_URL_PING      "https://speed.cloudflare.com/__down?bytes=0"
#define SPEED_TEST_URL_DOWN      "https://speed.cloudflare.com/__down?bytes=25000000"
#define SPEED_TEST_URL_UP        "https://speed.cloudflare.com/__up"
#define SPEED_TEST_URL_DATE      "http://speed.cloudflare.com/__down?bytes=0"
#define SPEED_TEST_UP_TOTAL      (20000000)
#define SPEED_TEST_CHUNK         (4096)
#define SPEED_TEST_META_MAX      (1536)
#define SPEED_TEST_HTTP_TIMEOUT  (10000)
#define SPEED_TEST_PROBE_TIMEOUT (3000)

#define SPEED_TEST_JOIN_MS       (20000)
#define SPEED_TEST_VALID_TIME    ((time_t)1735689600) /* 2025-01-01 UTC */
#define SPEED_TEST_PINGS         (8U)
#define SPEED_TEST_PROBES_MAX    (32U)
#define SPEED_TEST_PROBE_GAP_MS  (300U)
#define SPEED_TEST_DOWN_US       (12000000LL)
#define SPEED_TEST_UP_US         (12000000LL)
#define SPEED_TEST_SAMPLE_US     (200000LL)
#define SPEED_TEST_RAMP_US       (1000000LL)
#define SPEED_TEST_SAMPLES_MAX   (64U)
#define SPEED_TEST_SNAPS_MAX     (80U)
#define SPEED_TEST_POLL_MS       (50U)
#define SPEED_TEST_STREAMS_CAP   (8U)
#define SPEED_TEST_STREAM_STACK  (7168U)
#define SPEED_TEST_STREAM_PRIO   (5U)
#define SPEED_TEST_INTERNAL_KEEP (40960U)  /* internal RAM left free for others */
#define SPEED_TEST_RAMP_STEP_US  (1000000LL)
#define SPEED_TEST_RAMP_GAIN     (1.05f)
#define SPEED_TEST_FINAL_US      (4000000LL)
#define SPEED_TEST_FINAL_MIN_US  (2000000LL)
#ifdef CONFIG_LWIP_MAX_SOCKETS
#define SPEED_TEST_SOCKETS       (CONFIG_LWIP_MAX_SOCKETS)
#else
#define SPEED_TEST_SOCKETS       (10)
#endif
#define SPEED_TEST_SOCKETS_KEEP  (4U)      /* latency probe + 3 for the firmware */

#define SPEED_TEST_PI            (3.14159265f)
/* Dial sweep: a half dial from 9 o'clock round to 3 o'clock, so the live
 * number fits underneath it on a 64-pixel-high screen. */
#define SPEED_TEST_DIAL_START    (180.0f)
#define SPEED_TEST_DIAL_SWEEP    (180.0f)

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
    SPEED_UI_JOIN,
    SPEED_UI_READY,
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

/* Which step stopped the internet check (for the error screen). */
typedef enum
{
    SPEED_NET_UNKNOWN = 0,
    SPEED_NET_NO_DNS_SERVER,
    SPEED_NET_DNS,
    SPEED_NET_CLOCK,
    SPEED_NET_CERT,
    SPEED_NET_TIMEOUT,
    SPEED_NET_CONNECT,
    SPEED_NET_HTTP,
    SPEED_NET_MEM,
} speed_test_net_t;

typedef struct
{
    uint32_t ip;
    uint32_t gw;
    uint32_t dns;
    bool clock_ok;
    uint8_t kind;          /* speed_test_net_t */
    int http_status;
    int tls_code;
    int tls_flags;
    int err;
    int tls_err;
    int sock_errno;
    bool http_plain_ok;
    int http_plain_status;
} speed_test_diag_t;

typedef enum
{
    SPEED_JOB_JOIN = 0,
    SPEED_JOB_TEST,
} speed_test_job_t;

typedef struct
{
    volatile uint8_t phase;
    volatile uint8_t error;
    volatile bool finished;
    volatile float live;              /* Mbps, or ms during the ping step */
    volatile bool have_ping;
    volatile bool have_down;
    volatile bool have_up;
    volatile uint16_t sample_count;
    float samples[SPEED_TEST_SAMPLES_MAX];
    uint16_t down_count;
    uint16_t up_count;
    float down_samples[SPEED_TEST_SAMPLES_MAX];
    float up_samples[SPEED_TEST_SAMPLES_MAX];
    float down_mbps;
    float up_mbps;                    /* < 0 when the upload failed */
    uint32_t ping_ms;                 /* idle latency (median) */
    uint32_t jitter_ms;
    uint32_t lat_down_ms;             /* latency while downloading, 0 = none */
    uint32_t lat_up_ms;               /* latency while uploading, 0 = none */
    volatile uint8_t streams_live;    /* connections open right now */
    uint8_t down_streams;             /* connections the download used */
    uint8_t up_streams;               /* connections the upload used */
} speed_test_run_t;

typedef struct
{
    char isp[48];
    char iata[8];
    char city[32];
    int8_t rssi;
    uint8_t channel;
} speed_test_info_t;

static char s_sbus_user[] = "menu_speed_test";
static volatile bool s_active = false;
static volatile bool s_exit_requested = false;
static volatile bool s_cancel = false;
static volatile bool s_worker_running = false;
static volatile uint8_t s_pending_button = 0xFFU;
static bool s_buttons_subscribed = false;
static TaskHandle_t s_ui_task = NULL;
static speed_test_job_t s_job = SPEED_JOB_JOIN;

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

/* Loaded-latency prober (second HTTPS connection while data flows). */
static volatile bool s_probe_run = false;
static volatile bool s_probe_alive = false;
static volatile uint16_t s_probe_count = 0U;
static uint32_t s_probe_ms[SPEED_TEST_PROBES_MAX];

static speed_test_run_t s_run;
static speed_test_info_t s_info;
static speed_test_diag_t s_diag;
/* false: firmware certificate bundle; true: the app's own root list. */
static volatile bool s_use_own_roots = false;
/* TLS error read (and so cleared) by speed_tls_untrusted_, kept for the
 * error screen when no retry followed. */
static bool s_tls_stash_valid = false;
static int s_tls_stash_err = 0;
static int s_tls_stash_code = 0;
static int s_tls_stash_flags = 0;
static speed_test_ui_t s_ui = SPEED_UI_PICK;
static uint8_t s_result_page = 0U;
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

/* Copies text for the compact 3x5 font: upper case, unsupported marks to
 * spaces, repeated spaces folded, cut to max_chars. */
static void speed_tiny_copy_(char *out, size_t out_len, const char *in, size_t max_chars)
{
    size_t n = 0U;
    bool last_space = true;

    if(out_len == 0U)
    {
        return;
    }
    if(max_chars >= out_len)
    {
        max_chars = out_len - 1U;
    }
    for(const char *p = (in != NULL) ? in : ""; (*p != '\0') && (n < max_chars); p++)
    {
        char c = (char)toupper((unsigned char)*p);
        const bool ok = ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) ||
                        (c == '.') || (c == '-') || (c == ':') || (c == '/');
        if(!ok)
        {
            c = ' ';
        }
        if((c == ' ') && last_space)
        {
            continue;
        }
        out[n++] = c;
        last_space = (c == ' ');
    }
    while((n > 0U) && (out[n - 1U] == ' '))
    {
        n--;
    }
    out[n] = '\0';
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

/* Sorts in place (insertion sort, n <= 32) and returns the middle value. */
static uint32_t speed_median_(uint32_t *v, uint16_t n)
{
    if(n == 0U)
    {
        return 0U;
    }
    for(uint16_t i = 1U; i < n; i++)
    {
        const uint32_t key = v[i];
        uint16_t j = i;
        while((j > 0U) && (v[j - 1U] > key))
        {
            v[j] = v[j - 1U];
            j--;
        }
        v[j] = key;
    }
    return v[n / 2U];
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
        s_info.rssi = ap.rssi;
        s_info.channel = ap.primary;
    }
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if(netif != NULL)
    {
        esp_netif_ip_info_t ip_info;
        esp_netif_dns_info_t dns_info;
        (void)memset(&ip_info, 0, sizeof(ip_info));
        (void)memset(&dns_info, 0, sizeof(dns_info));
        if(esp_netif_get_ip_info(netif, &ip_info) == ESP_OK)
        {
            s_diag.ip = ip_info.ip.addr;
            s_diag.gw = ip_info.gw.addr;
        }
        if(esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns_info) == ESP_OK)
        {
            s_diag.dns = dns_info.ip.u_addr.ip4.addr;
        }
    }
    ESP_LOGW(SPEED_TAG, "joined: ip=%08x gw=%08x dns=%08x rssi=%d ch=%u",
             (unsigned)s_diag.ip, (unsigned)s_diag.gw, (unsigned)s_diag.dns,
             (int)s_info.rssi, (unsigned)s_info.channel);
    (void)snprintf(s_joined_ssid, sizeof(s_joined_ssid), "%.32s", s_ssid);
    s_joined = true;
    /* Give DHCP's DNS servers a moment to settle before the first lookup. */
    vTaskDelay(pdMS_TO_TICKS(300U));
    return SPEED_ERR_NONE;
}

/* =========================================================================
 * Network helpers
 * ========================================================================= */

static esp_http_client_handle_t speed_http_new_(const char *url, esp_http_client_method_t method, int timeout_ms)
{
    esp_http_client_config_t config = {
        .url = url,
        .method = method,
        .timeout_ms = timeout_ms,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .user_agent = "POOM-SpeedTest/1.3.0",
    };
    if(s_use_own_roots)
    {
        config.cert_pem = s_speed_test_roots_pem;
    }
    else
    {
        config.crt_bundle_attach = esp_crt_bundle_attach;
    }
    return esp_http_client_init(&config);
}

/* True when the handshake failed because no trusted root was found:
 * the bundle's verify callback reports MBEDTLS_ERR_X509_FATAL_ERROR, a plain
 * chain check reports CERT_VERIFY_FAILED with the NOT_TRUSTED flag. */
static bool speed_tls_untrusted_(esp_http_client_handle_t h)
{
    int code = 0;
    int flags = 0;
    if(h == NULL)
    {
        return false;
    }
    s_tls_stash_err = (int)esp_http_client_get_and_clear_last_tls_error(h, &code, &flags);
    s_tls_stash_code = code;
    s_tls_stash_flags = flags;
    s_tls_stash_valid = true;
    if((code == MBEDTLS_ERR_X509_FATAL_ERROR) || (code == -MBEDTLS_ERR_X509_FATAL_ERROR) ||
       ((flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) != 0))
    {
        ESP_LOGW(SPEED_TAG, "certificate not trusted by %s (tls_code=-0x%x flags=0x%x)",
                 s_use_own_roots ? "own roots" : "bundle",
                 (unsigned)((code < 0) ? -code : code), (unsigned)flags);
        return true;
    }
    return false;
}

static void speed_http_free_(esp_http_client_handle_t h)
{
    if(h != NULL)
    {
        (void)esp_http_client_close(h);
        (void)esp_http_client_cleanup(h);
    }
}

/* Days since 1970-01-01 for a civil date (proleptic Gregorian). */
static int64_t speed_days_from_civil_(int y, unsigned m, unsigned d)
{
    y -= (m <= 2U) ? 1 : 0;
    const int era = ((y >= 0) ? y : (y - 399)) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153U * ((m > 2U) ? (m - 3U) : (m + 9U)) + 2U) / 5U + d - 1U;
    const unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return (int64_t)era * 146097LL + (int64_t)doe - 719468LL;
}

/* Parses an HTTP Date header such as "Thu, 25 Dec 2026 14:20:35 GMT". */
static bool speed_parse_http_date_(const char *v, time_t *out)
{
    static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char mon[4] = {0};
    int day = 0;
    int year = 0;
    int hh = 0;
    int mm = 0;
    int ss = 0;
    const char *comma = (v != NULL) ? strchr(v, ',') : NULL;

    if((comma == NULL) ||
       (sscanf(comma + 1, " %d %3s %d %d:%d:%d", &day, mon, &year, &hh, &mm, &ss) != 6))
    {
        return false;
    }
    for(unsigned i = 0U; i < 12U; i++)
    {
        if(strcmp(mon, months[i]) == 0)
        {
            if((day < 1) || (day > 31) || (year < 2024) || (year > 2100) ||
               (hh < 0) || (hh > 23) || (mm < 0) || (mm > 59) || (ss < 0) || (ss > 60))
            {
                return false;
            }
            const int64_t days = speed_days_from_civil_(year, i + 1U, (unsigned)day);
            *out = (time_t)(days * 86400LL + (int64_t)hh * 3600LL + (int64_t)mm * 60LL + (int64_t)ss);
            return true;
        }
    }
    return false;
}

static esp_err_t speed_date_header_evt_(esp_http_client_event_t *evt)
{
    if((evt != NULL) && (evt->event_id == HTTP_EVENT_ON_HEADER) &&
       (evt->header_key != NULL) && (evt->header_value != NULL) &&
       (strcasecmp(evt->header_key, "Date") == 0))
    {
        time_t t = 0;
        if(speed_parse_http_date_(evt->header_value, &t) && (evt->user_data != NULL))
        {
            *(time_t *)evt->user_data = t;
        }
    }
    return ESP_OK;
}

/* Sets the clock from the Date header of a plain-HTTP reply (used when NTP
 * is blocked). Any reply carries the header, a redirect included. */
static bool speed_clock_from_http_(void)
{
    time_t server_time = 0;
    const esp_http_client_config_t config = {
        .url = SPEED_TEST_URL_DATE,
        .method = HTTP_METHOD_GET,
        .timeout_ms = SPEED_TEST_HTTP_TIMEOUT,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
        .event_handler = speed_date_header_evt_,
        .user_data = &server_time,
        .user_agent = "POOM-SpeedTest/1.3.0",
    };
    esp_http_client_handle_t h = esp_http_client_init(&config);
    if(h == NULL)
    {
        return false;
    }
    (void)esp_http_client_perform(h);
    speed_http_free_(h);
    if(server_time < SPEED_TEST_VALID_TIME)
    {
        return false;
    }
    const struct timeval tv = {.tv_sec = server_time, .tv_usec = 0};
    return settimeofday(&tv, NULL) == 0;
}

/* Certificate checks fail on a clock that still says 1970. */
static void speed_sync_clock_(void)
{
    if(time(NULL) >= SPEED_TEST_VALID_TIME)
    {
        s_diag.clock_ok = true;
        ESP_LOGW(SPEED_TAG, "clock already set: %lld", (long long)time(NULL));
        return;
    }
    const esp_err_t ntp = poom_game_store_sync_time();
    ESP_LOGW(SPEED_TAG, "ntp: %s, time=%lld", esp_err_to_name(ntp), (long long)time(NULL));
    if((ntp == ESP_OK) && (time(NULL) >= SPEED_TEST_VALID_TIME))
    {
        s_diag.clock_ok = true;
        return;
    }
    s_diag.clock_ok = speed_clock_from_http_() && (time(NULL) >= SPEED_TEST_VALID_TIME);
    ESP_LOGW(SPEED_TAG, "http date fallback: %s, time=%lld", s_diag.clock_ok ? "ok" : "failed", (long long)time(NULL));
}

/* Plain-HTTP reach check (no TLS) to tell a TLS problem from a network one. */
static void speed_check_plain_http_(void)
{
    time_t ignored = 0;
    const esp_http_client_config_t config = {
        .url = SPEED_TEST_URL_DATE,
        .method = HTTP_METHOD_GET,
        .timeout_ms = SPEED_TEST_HTTP_TIMEOUT,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
        .event_handler = speed_date_header_evt_,
        .user_data = &ignored,
        .user_agent = "POOM-SpeedTest/1.3.0",
    };
    esp_http_client_handle_t h = esp_http_client_init(&config);
    if(h == NULL)
    {
        return;
    }
    const esp_err_t err = esp_http_client_perform(h);
    s_diag.http_plain_status = esp_http_client_get_status_code(h);
    s_diag.http_plain_ok = (err == ESP_OK) && (s_diag.http_plain_status > 0);
    ESP_LOGW(SPEED_TAG, "plain http check: err=%s status=%d errno=%d",
             esp_err_to_name(err), s_diag.http_plain_status, esp_http_client_get_errno(h));
    speed_http_free_(h);
}

/* Records why an HTTPS request to the test server failed. */
static void speed_note_failure_(esp_http_client_handle_t h, esp_err_t err)
{
    int code = 0;
    int flags = 0;
    esp_err_t tls = ESP_OK;

    if(h != NULL)
    {
        tls = esp_http_client_get_and_clear_last_tls_error(h, &code, &flags);
        s_diag.http_status = esp_http_client_get_status_code(h);
        s_diag.sock_errno = esp_http_client_get_errno(h);
        if((tls == ESP_OK) && (code == 0) && (flags == 0) && s_tls_stash_valid)
        {
            tls = (esp_err_t)s_tls_stash_err;
            code = s_tls_stash_code;
            flags = s_tls_stash_flags;
        }
    }
    s_tls_stash_valid = false;
    s_diag.tls_code = code;
    s_diag.tls_flags = flags;
    s_diag.err = (int)err;
    s_diag.tls_err = (int)tls;
    ESP_LOGE(SPEED_TAG, "https failed: err=%s (0x%x) tls_err=0x%x tls_code=-0x%x flags=0x%x status=%d errno=%d time=%lld",
             esp_err_to_name(err), (unsigned)err, (unsigned)tls,
             (unsigned)((code < 0) ? -code : code), (unsigned)flags,
             s_diag.http_status, s_diag.sock_errno, (long long)time(NULL));
    speed_log_heap_("https failed");
    speed_check_plain_http_();

    if((err == ESP_OK) && (s_diag.http_status != 200) && (s_diag.http_status != 0))
    {
        s_diag.kind = (uint8_t)SPEED_NET_HTTP;
    }
    else if(err == ESP_ERR_NO_MEM)
    {
        s_diag.kind = (uint8_t)SPEED_NET_MEM;
    }
    else if(tls == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME)
    {
        s_diag.kind = (uint8_t)((s_diag.dns == 0U) ? SPEED_NET_NO_DNS_SERVER : SPEED_NET_DNS);
    }
    else if((flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) != 0)
    {
        s_diag.kind = (uint8_t)SPEED_NET_CLOCK;
    }
    else if(flags != 0)
    {
        s_diag.kind = (uint8_t)(s_diag.clock_ok ? SPEED_NET_CERT : SPEED_NET_CLOCK);
    }
    else if((err == ESP_ERR_TIMEOUT) || (tls == ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT))
    {
        s_diag.kind = (uint8_t)SPEED_NET_TIMEOUT;
    }
    else if(!s_diag.clock_ok)
    {
        s_diag.kind = (uint8_t)SPEED_NET_CLOCK;
    }
    else
    {
        s_diag.kind = (uint8_t)SPEED_NET_CONNECT;
    }
}

/* ISP name and test server (Cloudflare data centre) for the GO screen.
 * Not fatal: the test still runs if this lookup fails. */
static void speed_fetch_meta_(void)
{
    char *body = calloc(1U, (size_t)SPEED_TEST_META_MAX + 1U);
    esp_http_client_handle_t h = NULL;
    int used = 0;

    if(body == NULL)
    {
        return;
    }
    h = speed_http_new_(SPEED_TEST_URL_META, HTTP_METHOD_GET, SPEED_TEST_HTTP_TIMEOUT);
    speed_log_heap_("meta");
    bool opened = (h != NULL) && (esp_http_client_open(h, 0) == ESP_OK);
    if(!opened && (h != NULL) && !s_use_own_roots && speed_tls_untrusted_(h))
    {
        /* The bundle can't vouch for the server: switch to our own roots. */
        speed_http_free_(h);
        s_use_own_roots = true;
        h = speed_http_new_(SPEED_TEST_URL_META, HTTP_METHOD_GET, SPEED_TEST_HTTP_TIMEOUT);
        opened = (h != NULL) && (esp_http_client_open(h, 0) == ESP_OK);
    }
    if(!opened || (esp_http_client_fetch_headers(h) < 0) || (esp_http_client_get_status_code(h) != 200))
    {
        int code = 0;
        int flags = 0;
        const esp_err_t tls = (h != NULL) ? esp_http_client_get_and_clear_last_tls_error(h, &code, &flags) : ESP_OK;
        ESP_LOGE(SPEED_TAG, "meta failed: status=%d tls_err=0x%x tls_code=-0x%x flags=0x%x errno=%d",
                 (h != NULL) ? esp_http_client_get_status_code(h) : -1, (unsigned)tls,
                 (unsigned)((code < 0) ? -code : code), (unsigned)flags,
                 (h != NULL) ? esp_http_client_get_errno(h) : 0);
        goto end;
    }
    while(used < SPEED_TEST_META_MAX)
    {
        const int n = esp_http_client_read(h, body + used, SPEED_TEST_META_MAX - used);
        if(n <= 0)
        {
            break;
        }
        used += n;
    }
    body[used] = '\0';
    ESP_LOGW(SPEED_TAG, "meta ok: %d bytes", used);

    cJSON *root = cJSON_Parse(body);
    if(root != NULL)
    {
        const cJSON *isp = cJSON_GetObjectItemCaseSensitive(root, "asOrganization");
        const cJSON *colo = cJSON_GetObjectItemCaseSensitive(root, "colo");
        if(cJSON_IsString(isp) && (isp->valuestring != NULL))
        {
            (void)snprintf(s_info.isp, sizeof(s_info.isp), "%.47s", isp->valuestring);
        }
        if(cJSON_IsObject(colo))
        {
            const cJSON *iata = cJSON_GetObjectItemCaseSensitive(colo, "iata");
            const cJSON *city = cJSON_GetObjectItemCaseSensitive(colo, "city");
            if(cJSON_IsString(iata) && (iata->valuestring != NULL))
            {
                (void)snprintf(s_info.iata, sizeof(s_info.iata), "%.7s", iata->valuestring);
            }
            if(cJSON_IsString(city) && (city->valuestring != NULL))
            {
                (void)snprintf(s_info.city, sizeof(s_info.city), "%.31s", city->valuestring);
            }
        }
        else if(cJSON_IsString(colo) && (colo->valuestring != NULL))
        {
            (void)snprintf(s_info.iata, sizeof(s_info.iata), "%.7s", colo->valuestring);
        }
        cJSON_Delete(root);
    }

end:
    speed_http_free_(h);
    free(body);
}

/* =========================================================================
 * Loaded latency: pings on a second connection while data flows
 * ========================================================================= */

static void speed_probe_task_(void *arg)
{
    (void)arg;
    esp_http_client_handle_t h = speed_http_new_(SPEED_TEST_URL_PING, HTTP_METHOD_GET, SPEED_TEST_PROBE_TIMEOUT);
    bool warm = false;

    while(s_probe_run && !s_cancel && (h != NULL))
    {
        const int64_t t0 = speed_now_us_();
        const esp_err_t err = esp_http_client_perform(h);
        const int64_t dt = speed_now_us_() - t0;
        if((err == ESP_OK) && (esp_http_client_get_status_code(h) == 200))
        {
            /* The first request also pays for the TLS handshake: skip it. */
            if(warm && s_probe_run && (s_probe_count < SPEED_TEST_PROBES_MAX))
            {
                s_probe_ms[s_probe_count] = (uint32_t)((dt + 500LL) / 1000LL);
                s_probe_count = (uint16_t)(s_probe_count + 1U);
            }
            warm = true;
        }
        vTaskDelay(pdMS_TO_TICKS(SPEED_TEST_PROBE_GAP_MS));
    }

    speed_http_free_(h);
    s_probe_alive = false;
    vTaskDelete(NULL);
}

static void speed_probe_start_(void)
{
    s_probe_count = 0U;
    s_probe_run = true;
    s_probe_alive = true;
    if(xTaskCreate(speed_probe_task_, "speed_test_lat", SPEED_TEST_PROBE_STACK, NULL,
                   SPEED_TEST_PROBE_PRIO, NULL) != pdPASS)
    {
        s_probe_run = false;
        s_probe_alive = false;
    }
}

/* Stops the prober and returns the median loaded latency (0 = none). */
static uint32_t speed_probe_stop_(void)
{
    s_probe_run = false;
    for(unsigned i = 0U; s_probe_alive && (i < 80U); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(50U));
    }
    if(s_probe_alive)
    {
        return 0U; /* still stuck in a request; report no figure */
    }
    return speed_median_(s_probe_ms, s_probe_count);
}

/* =========================================================================
 * Parallel connections
 *
 * One TCP connection over an 80-90 ms path is held back by its window, so
 * the test opens connections one at a time, about a second apart, while the
 * total keeps climbing, and stops adding once it levels off. Each connection
 * runs in its own task with its own HTTPS client and only ever writes its own
 * byte counter; the measuring task adds them up.
 * ========================================================================= */

typedef struct
{
    TaskHandle_t task;
    volatile uint32_t bytes;
    volatile bool run;
    volatile bool alive;
    volatile bool ok;      /* the server answered and data moved */
    bool up;
    bool ext;              /* stack in PSRAM: deleted by the owner, not itself */
    char *rx;              /* download buffer, freed by the task */
} speed_stream_t;

static speed_stream_t s_streams[SPEED_TEST_STREAMS_CAP];
static const char s_up_payload[SPEED_TEST_CHUNK] = {[0 ... (SPEED_TEST_CHUNK - 1)] = 0x5A};

static int64_t s_snap_t[SPEED_TEST_SNAPS_MAX];
static int64_t s_snap_b[SPEED_TEST_SNAPS_MAX];
static uint16_t s_snap_n = 0U;

/* Connections this build can spare: one goes to the latency probe and a few
 * stay free for the rest of the firmware. */
static unsigned speed_streams_max_(void)
{
    unsigned n = SPEED_TEST_STREAMS_CAP;
    const unsigned spare = (unsigned)SPEED_TEST_SOCKETS - SPEED_TEST_SOCKETS_KEEP;
    if(((unsigned)SPEED_TEST_SOCKETS <= SPEED_TEST_SOCKETS_KEEP) || (spare < 1U))
    {
        return 1U;
    }
    if(spare < n)
    {
        n = spare;
    }
    return n;
}

static unsigned speed_streams_alive_(void)
{
    unsigned n = 0U;
    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        if(s_streams[i].alive)
        {
            n++;
        }
    }
    return n;
}

static int64_t speed_streams_bytes_(void)
{
    int64_t total = 0;
    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        total += (int64_t)s_streams[i].bytes;
    }
    return total;
}

/* Frees the PSRAM stacks of connections that have finished. */
static void speed_streams_reap_(void)
{
    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        speed_stream_t *st = &s_streams[i];
        if((st->task == NULL) || st->alive)
        {
            continue;
        }
#if CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM && CONFIG_SPIRAM
        if(st->ext)
        {
            if(eTaskGetState(st->task) != eSuspended)
            {
                continue; /* not parked yet, try again later */
            }
            vTaskDeleteWithCaps(st->task);
        }
#endif
        st->task = NULL;
    }
}

static bool speed_streams_parked_(void)
{
    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        if(s_streams[i].task != NULL)
        {
            return false;
        }
    }
    return true;
}

static void speed_stream_task_(void *arg)
{
    speed_stream_t *st = (speed_stream_t *)arg;
    esp_http_client_handle_t h = NULL;

    if(st->up)
    {
        h = speed_http_new_(SPEED_TEST_URL_UP, HTTP_METHOD_POST, SPEED_TEST_HTTP_TIMEOUT);
    }
    else
    {
        h = speed_http_new_(SPEED_TEST_URL_DOWN, HTTP_METHOD_GET, SPEED_TEST_HTTP_TIMEOUT);
    }

    /* Each pass is one request; a finished body starts another. */
    while((h != NULL) && st->run && !s_cancel)
    {
        bool again = false;
        if(st->up)
        {
            int64_t sent = 0;
            (void)esp_http_client_set_header(h, "Content-Type", "application/octet-stream");
            if(esp_http_client_open(h, SPEED_TEST_UP_TOTAL) != ESP_OK)
            {
                break;
            }
            while(st->run && !s_cancel && (sent < (int64_t)SPEED_TEST_UP_TOTAL))
            {
                int len = SPEED_TEST_CHUNK;
                const int64_t left = (int64_t)SPEED_TEST_UP_TOTAL - sent;
                if(left < (int64_t)len)
                {
                    len = (int)left;
                }
                const int n = esp_http_client_write(h, s_up_payload, len);
                if(n <= 0)
                {
                    break;
                }
                sent += n;
                st->bytes = st->bytes + (uint32_t)n;
                st->ok = true;
            }
            if(sent >= (int64_t)SPEED_TEST_UP_TOTAL)
            {
                (void)esp_http_client_fetch_headers(h);
                again = true;
            }
        }
        else
        {
            if(esp_http_client_open(h, 0) != ESP_OK)
            {
                break;
            }
            if((esp_http_client_fetch_headers(h) < 0) || (esp_http_client_get_status_code(h) != 200))
            {
                break;
            }
            while(st->run && !s_cancel)
            {
                const int n = esp_http_client_read(h, st->rx, SPEED_TEST_CHUNK);
                if(n <= 0)
                {
                    again = (n == 0) && esp_http_client_is_complete_data_received(h);
                    break;
                }
                st->bytes = st->bytes + (uint32_t)n;
                st->ok = true;
            }
        }
        (void)esp_http_client_close(h);
        if(!again)
        {
            break;
        }
    }

    speed_http_free_(h);
    free(st->rx);
    st->rx = NULL;
    st->alive = false;
    if(st->ext)
    {
        for(;;)
        {
            vTaskSuspend(NULL); /* the owner frees this task's PSRAM stack */
        }
    }
    vTaskDelete(NULL);
}

static bool speed_stream_start_(speed_stream_t *st, bool up)
{
    BaseType_t created = pdFAIL;

    if((st->task != NULL) || st->alive)
    {
        return false;
    }
    (void)memset(st, 0, sizeof(*st));
    st->up = up;
    if(!up)
    {
        st->rx = malloc(SPEED_TEST_CHUNK);
        if(st->rx == NULL)
        {
            return false;
        }
    }
    st->run = true;
    st->alive = true;

#if CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM && CONFIG_SPIRAM
    st->ext = true;
    created = xTaskCreateWithCaps(speed_stream_task_, "speed_test_tcp", SPEED_TEST_STREAM_STACK, st,
                                  SPEED_TEST_STREAM_PRIO, &st->task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(created != pdPASS)
    {
        st->ext = false;
        st->task = NULL;
    }
#endif
    /* Internal RAM only while plenty is left for Wi-Fi and the rest. */
    if((created != pdPASS) &&
       (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >
        (size_t)(SPEED_TEST_STREAM_STACK + SPEED_TEST_INTERNAL_KEEP)))
    {
        created = xTaskCreate(speed_stream_task_, "speed_test_tcp", SPEED_TEST_STREAM_STACK, st,
                              SPEED_TEST_STREAM_PRIO, &st->task);
        if(created != pdPASS)
        {
            st->task = NULL;
        }
    }
    if(created != pdPASS)
    {
        st->run = false;
        st->alive = false;
        free(st->rx);
        st->rx = NULL;
        return false;
    }
    return true;
}

/* Asks every connection to stop and waits for them (data is flowing, so a
 * read or write returns quickly; a stuck one gives up at the HTTP timeout). */
static void speed_streams_stop_(void)
{
    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        s_streams[i].run = false;
    }
    for(unsigned i = 0U; (speed_streams_alive_() > 0U) && (i < 240U); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(50U));
    }
    for(unsigned i = 0U; !speed_streams_parked_() && (i < 20U); i++)
    {
        speed_streams_reap_();
        if(!speed_streams_parked_())
        {
            vTaskDelay(pdMS_TO_TICKS(10U));
        }
    }
}

static void speed_snap_(int64_t t, int64_t b)
{
    if(s_snap_n < SPEED_TEST_SNAPS_MAX)
    {
        s_snap_t[s_snap_n] = t;
        s_snap_b[s_snap_n] = b;
        s_snap_n = (uint16_t)(s_snap_n + 1U);
    }
}

/* Average from the first snapshot at or after t_from to the end. */
static float speed_snap_rate_(int64_t t_from, int64_t t_end, int64_t b_end)
{
    for(uint16_t i = 0U; i < s_snap_n; i++)
    {
        if(s_snap_t[i] >= t_from)
        {
            return speed_mbps_(b_end - s_snap_b[i], t_end - s_snap_t[i]);
        }
    }
    return 0.0f;
}

/* =========================================================================
 * Measurements
 * ========================================================================= */

/* Idle latency: one warm-up request opens TLS, then each request on the
 * same kept-alive connection costs one round trip plus a tiny reply. */
static bool speed_measure_ping_(void)
{
    uint32_t times[SPEED_TEST_PINGS];
    unsigned got = 0U;
    bool ok = false;

    s_run.phase = SPEED_PH_PING;
    speed_reset_samples_();

    esp_http_client_handle_t h = speed_http_new_(SPEED_TEST_URL_PING, HTTP_METHOD_GET, SPEED_TEST_HTTP_TIMEOUT);
    if(h == NULL)
    {
        s_diag.kind = (uint8_t)SPEED_NET_MEM;
        return false;
    }
    {
        esp_err_t warm = esp_http_client_perform(h);
        if((warm != ESP_OK) && !s_use_own_roots && speed_tls_untrusted_(h))
        {
            /* The bundle can't vouch for the server: switch to our own roots. */
            speed_http_free_(h);
            s_use_own_roots = true;
            s_tls_stash_valid = false;
            h = speed_http_new_(SPEED_TEST_URL_PING, HTTP_METHOD_GET, SPEED_TEST_HTTP_TIMEOUT);
            if(h == NULL)
            {
                s_diag.kind = (uint8_t)SPEED_NET_MEM;
                return false;
            }
            warm = esp_http_client_perform(h);
        }
        if((warm != ESP_OK) || (esp_http_client_get_status_code(h) != 200))
        {
            speed_note_failure_(h, warm);
            goto end;
        }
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
        vTaskDelay(pdMS_TO_TICKS(120U));
    }

    if(got > 0U)
    {
        uint32_t jitter_sum = 0U;
        for(unsigned i = 1U; i < got; i++)
        {
            jitter_sum += (times[i] > times[i - 1U]) ? (times[i] - times[i - 1U]) : (times[i - 1U] - times[i]);
        }
        s_run.jitter_ms = (got > 1U) ? (jitter_sum / (uint32_t)(got - 1U)) : 0U;
        s_run.ping_ms = speed_median_(times, (uint16_t)got);
        s_run.have_ping = true;
        ok = true;
    }

end:
    speed_http_free_(h);
    return ok;
}

/* Shared sampler for both directions. Updates the live value and graph every
 * SPEED_TEST_SAMPLE_US (the ramp-up mark is no longer used for the result). */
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

static void speed_keep_samples_(float *dst, uint16_t *count)
{
    uint16_t n = s_run.sample_count;
    if(n > SPEED_TEST_SAMPLES_MAX)
    {
        n = SPEED_TEST_SAMPLES_MAX;
    }
    (void)memcpy(dst, s_run.samples, (size_t)n * sizeof(float));
    *count = n;
}

/* One direction: starts with a single connection, adds one about every
 * second while the total keeps climbing (two flat seconds end the ramp), and
 * reports the average over the steady part at the end. */
static bool speed_measure_dir_(bool up)
{
    speed_meter_t m;
    bool ok = false;
    const unsigned max = speed_streams_max_();
    const int64_t dur = up ? SPEED_TEST_UP_US : SPEED_TEST_DOWN_US;
    unsigned open = 0U;
    unsigned misses = 0U;
    bool ramping = (max > 1U);
    float best = 0.0f;
    int64_t t_prev = 0;
    int64_t b_prev = 0;
    int64_t t_last_add = 0;
    int64_t t_snap = 0;
    int64_t total = 0;
    int64_t now = 0;

    s_run.phase = up ? SPEED_PH_UP : SPEED_PH_DOWN;
    s_run.streams_live = 0U;
    speed_reset_samples_();
    speed_streams_reap_();
    if((speed_streams_alive_() > 0U) || !speed_streams_parked_())
    {
        return false; /* an earlier connection is still winding down */
    }
    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        s_streams[i].bytes = 0U; /* the totals below start from zero */
    }

    if(!speed_stream_start_(&s_streams[0], up))
    {
        return false;
    }
    open = 1U;
    s_run.streams_live = 1U;

    /* Wait out the first handshake so it isn't counted as slow speed. */
    now = speed_now_us_();
    {
        const int64_t t_wait = now;
        while(!s_cancel && s_streams[0].alive && !s_streams[0].ok &&
              ((now - t_wait) < ((int64_t)SPEED_TEST_HTTP_TIMEOUT * 1000LL)))
        {
            vTaskDelay(pdMS_TO_TICKS(20U));
            now = speed_now_us_();
        }
    }
    if(s_cancel || !s_streams[0].ok)
    {
        speed_streams_stop_();
        return false;
    }

    speed_probe_start_();
    speed_meter_start_(&m);
    s_snap_n = 0U;
    total = speed_streams_bytes_();
    m.bytes = total;
    m.bytes_sample = total;
    t_prev = m.t_start;
    b_prev = total;
    t_last_add = m.t_start;
    t_snap = m.t_start;
    now = m.t_start;
    speed_snap_(now, total);

    while(!s_cancel && ((now - m.t_start) < dur))
    {
        vTaskDelay(pdMS_TO_TICKS(SPEED_TEST_POLL_MS));
        now = speed_now_us_();
        total = speed_streams_bytes_();
        speed_meter_add_(&m, total - m.bytes);
        if((now - t_snap) >= SPEED_TEST_SAMPLE_US)
        {
            speed_snap_(now, total);
            t_snap = now;
        }
        if(speed_streams_alive_() == 0U)
        {
            break; /* every connection has dropped */
        }
        if(ramping && ((now - t_prev) >= SPEED_TEST_RAMP_STEP_US))
        {
            const float r = speed_mbps_(total - b_prev, now - t_prev);
            t_prev = now;
            b_prev = total;
            if(r > (best * SPEED_TEST_RAMP_GAIN))
            {
                best = r;
                misses = 0U;
                if((open < max) && speed_stream_start_(&s_streams[open], up))
                {
                    open++;
                    s_run.streams_live = (uint8_t)open;
                    t_last_add = now;
                }
                else
                {
                    ramping = false; /* at the cap, or no room for another */
                }
            }
            else
            {
                if(r > best)
                {
                    best = r;
                }
                misses++;
                if(misses >= 2U)
                {
                    ramping = false;
                }
            }
        }
    }

    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        s_streams[i].run = false;
    }

    if(!s_cancel && (total > 65536))
    {
        /* Steady part: from a second after the last connection was added,
         * at most the last few seconds and at least the last two. */
        int64_t t_from = t_last_add + SPEED_TEST_RAMP_STEP_US;
        if((now - t_from) > SPEED_TEST_FINAL_US)
        {
            t_from = now - SPEED_TEST_FINAL_US;
        }
        if((now - t_from) < SPEED_TEST_FINAL_MIN_US)
        {
            t_from = now - SPEED_TEST_FINAL_MIN_US;
        }
        if(t_from < m.t_start)
        {
            t_from = m.t_start;
        }
        const float v = speed_snap_rate_(t_from, now, total);
        if(up)
        {
            s_run.up_mbps = v;
            s_run.up_streams = (uint8_t)open;
            speed_keep_samples_(s_run.up_samples, &s_run.up_count);
            s_run.have_up = true;
        }
        else
        {
            s_run.down_mbps = v;
            s_run.down_streams = (uint8_t)open;
            speed_keep_samples_(s_run.down_samples, &s_run.down_count);
            s_run.have_down = true;
        }
        ok = true;
    }

    {
        const uint32_t lat = speed_probe_stop_();
        if(up)
        {
            s_run.lat_up_ms = lat;
        }
        else
        {
            s_run.lat_down_ms = lat;
        }
    }
    speed_streams_stop_();
    return ok;
}

static void speed_worker_task_(void *arg)
{
    (void)arg;
    speed_test_err_t err = SPEED_ERR_NONE;

    s_run.phase = SPEED_PH_CONNECT;
    err = speed_wifi_join_();
    if(err != SPEED_ERR_NONE)
    {
        goto done;
    }
    speed_sync_clock_();

    if(s_job == SPEED_JOB_JOIN)
    {
        (void)memset(s_info.isp, 0, sizeof(s_info.isp));
        (void)memset(s_info.iata, 0, sizeof(s_info.iata));
        (void)memset(s_info.city, 0, sizeof(s_info.city));
        speed_fetch_meta_();
        goto done;
    }

    if(!speed_measure_ping_())
    {
        err = s_cancel ? SPEED_ERR_CANCEL : SPEED_ERR_NET;
        goto done;
    }
    if(!speed_measure_dir_(false))
    {
        err = s_cancel ? SPEED_ERR_CANCEL : SPEED_ERR_DOWN;
        goto done;
    }
    if(!speed_measure_dir_(true))
    {
        if(s_cancel)
        {
            err = SPEED_ERR_CANCEL;
            goto done;
        }
        s_run.up_mbps = -1.0f; /* show "--" but keep the download result */
    }

done:
    s_run.error = (uint8_t)err;
    s_run.phase = SPEED_PH_DONE;
    s_run.finished = true;
    s_worker_running = false;
    vTaskDelete(NULL);
}

static void speed_start_job_(speed_test_job_t job)
{
    speed_streams_reap_();
    if(s_worker_running || s_probe_alive || (speed_streams_alive_() > 0U) || !speed_streams_parked_())
    {
        return;
    }
    if(job == SPEED_JOB_JOIN)
    {
        if((s_profiles == NULL) || (s_selected >= s_profile_count))
        {
            return;
        }
        (void)snprintf(s_ssid, sizeof(s_ssid), "%.32s", s_profiles[s_selected].ssid);
        (void)snprintf(s_pass, sizeof(s_pass), "%.63s", s_profiles[s_selected].pass);
    }

    (void)memset(&s_run, 0, sizeof(s_run));
    s_diag.kind = (uint8_t)SPEED_NET_UNKNOWN;
    s_diag.http_status = 0;
    s_diag.tls_code = 0;
    s_diag.tls_flags = 0;
    if(job == SPEED_JOB_JOIN)
    {
        (void)memset(&s_diag, 0, sizeof(s_diag));
    }
    s_run.phase = SPEED_PH_CONNECT;
    s_job = job;
    s_cancel = false;
    s_needle = 0.0f;
    s_chimed = false;
    s_result_page = 0U;
    s_worker_running = true;
    if(xTaskCreate(speed_worker_task_, "speed_test_net", SPEED_TEST_WORK_STACK, NULL,
                   SPEED_TEST_WORK_PRIO, NULL) != pdPASS)
    {
        s_worker_running = false;
        s_run.error = (uint8_t)SPEED_ERR_MEM;
        s_run.finished = true;
    }
    s_ui = (job == SPEED_JOB_JOIN) ? SPEED_UI_JOIN : SPEED_UI_RUN;
}

/* =========================================================================
 * Drawing helpers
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

static void speed_tiny_(int16_t x, int16_t y, const char *s)
{
    poom_arduboy_draw_tiny_text(x, y, s, WHITE);
}

static void speed_tiny_right_(int16_t right_x, int16_t y, const char *s)
{
    speed_tiny_((int16_t)(right_x - poom_arduboy_tiny_text_width(s)), y, s);
}

static void speed_tiny_center_(int16_t cx, int16_t y, const char *s)
{
    speed_tiny_((int16_t)(cx - poom_arduboy_tiny_text_width(s) / 2), y, s);
}

/* 5x5 arrow (download points down, upload points up). */
static void speed_arrow_(int16_t x, int16_t y, bool down)
{
    poom_arduboy_draw_fast_vline((int16_t)(x + 2), y, 5, WHITE);
    if(down)
    {
        poom_arduboy_draw_pixel(x, (int16_t)(y + 2), WHITE);
        poom_arduboy_draw_pixel((int16_t)(x + 4), (int16_t)(y + 2), WHITE);
        poom_arduboy_draw_pixel((int16_t)(x + 1), (int16_t)(y + 3), WHITE);
        poom_arduboy_draw_pixel((int16_t)(x + 3), (int16_t)(y + 3), WHITE);
    }
    else
    {
        poom_arduboy_draw_pixel(x, (int16_t)(y + 2), WHITE);
        poom_arduboy_draw_pixel((int16_t)(x + 4), (int16_t)(y + 2), WHITE);
        poom_arduboy_draw_pixel((int16_t)(x + 1), (int16_t)(y + 1), WHITE);
        poom_arduboy_draw_pixel((int16_t)(x + 3), (int16_t)(y + 1), WHITE);
    }
}

/* 6x5 ping badge: a tiny pulse trace. */
static void speed_ping_icon_(int16_t x, int16_t y)
{
    poom_arduboy_draw_pixel(x, (int16_t)(y + 3), WHITE);
    poom_arduboy_draw_pixel((int16_t)(x + 1), (int16_t)(y + 3), WHITE);
    poom_arduboy_draw_fast_vline((int16_t)(x + 2), y, 5, WHITE);
    poom_arduboy_draw_pixel((int16_t)(x + 3), (int16_t)(y + 4), WHITE);
    poom_arduboy_draw_fast_vline((int16_t)(x + 4), (int16_t)(y + 1), 3, WHITE);
    poom_arduboy_draw_pixel((int16_t)(x + 5), (int16_t)(y + 3), WHITE);
}

static void speed_polar_(int16_t cx, int16_t cy, float r, float a, int16_t *x, int16_t *y)
{
    *x = (int16_t)(cx + lroundf(r * cosf(a)));
    *y = (int16_t)(cy - lroundf(r * sinf(a)));
}

static void speed_draw_wifi_icon_(int16_t cx, int16_t cy, unsigned arcs, unsigned step)
{
    int16_t x;
    int16_t y;
    poom_arduboy_fill_rect((int16_t)(cx - 1), (int16_t)(cy - 1), 3, 3, WHITE);
    for(unsigned k = 1U; k <= arcs; k++)
    {
        for(int deg = 40; deg <= 140; deg += 3)
        {
            speed_polar_(cx, cy, (float)(k * step), (float)deg * SPEED_TEST_PI / 180.0f, &x, &y);
            poom_arduboy_draw_pixel(x, y, WHITE);
        }
    }
}

/* =========================================================================
 * Dial: piecewise scale 0 1 5 10 20 30 50 75 100, marks evenly spaced
 * ========================================================================= */

static const float s_dial_marks[] = {0.0f, 1.0f, 5.0f, 10.0f, 20.0f, 30.0f, 50.0f, 75.0f, 100.0f};
#define SPEED_DIAL_MARKS ((unsigned)(sizeof(s_dial_marks) / sizeof(s_dial_marks[0])))

static float speed_dial_frac_(float mbps)
{
    const float v = speed_clampf_(mbps, 0.0f, 100.0f);
    for(unsigned i = 1U; i < SPEED_DIAL_MARKS; i++)
    {
        if(v <= s_dial_marks[i])
        {
            const float seg = (v - s_dial_marks[i - 1U]) / (s_dial_marks[i] - s_dial_marks[i - 1U]);
            return ((float)(i - 1U) + seg) / (float)(SPEED_DIAL_MARKS - 1U);
        }
    }
    return 1.0f;
}

/* Angle in radians for a dial fraction (0 = left end, 1 = right end). */
static float speed_dial_angle_(float frac)
{
    const float deg = SPEED_TEST_DIAL_START - SPEED_TEST_DIAL_SWEEP * speed_clampf_(frac, 0.0f, 1.0f);
    return deg * SPEED_TEST_PI / 180.0f;
}

static void speed_draw_dial_(int16_t cx, int16_t cy, int16_t r, float frac)
{
    static const char *const labels[] = {"0", "1", "5", "10", "20", "30", "50", "75", "100"};
    const float fill = speed_clampf_(frac, 0.0f, 1.0f);
    int16_t x;
    int16_t y;

    /* Track: thin ring with dotted inner edge; filled part: thick solid
     * band from zero up to the needle. */
    for(int step = 0; step <= 120; step++)
    {
        const float f = (float)step / 120.0f;
        const float a = speed_dial_angle_(f);
        if(f <= fill)
        {
            for(int16_t k = 0; k <= 3; k++)
            {
                speed_polar_(cx, cy, (float)(r - k), a, &x, &y);
                poom_arduboy_draw_pixel(x, y, WHITE);
            }
        }
        else
        {
            speed_polar_(cx, cy, (float)r, a, &x, &y);
            poom_arduboy_draw_pixel(x, y, WHITE);
            if((step % 3) == 0)
            {
                speed_polar_(cx, cy, (float)(r - 3), a, &x, &y);
                poom_arduboy_draw_pixel(x, y, WHITE);
            }
        }
    }

    /* Scale labels just outside the ring. */
    for(unsigned i = 0U; i < SPEED_DIAL_MARKS; i++)
    {
        const float a = speed_dial_angle_((float)i / (float)(SPEED_DIAL_MARKS - 1U));
        speed_polar_(cx, cy, (float)(r + 5), a, &x, &y);
        const int16_t w = poom_arduboy_tiny_text_width(labels[i]);
        speed_tiny_((int16_t)(x - w / 2), (int16_t)(y - 2), labels[i]);
    }

    /* Needle: tapered wedge from the hub. */
    const float a = speed_dial_angle_(fill);
    int16_t tx;
    int16_t ty;
    int16_t bx1;
    int16_t by1;
    int16_t bx2;
    int16_t by2;
    speed_polar_(cx, cy, (float)(r - 5), a, &tx, &ty);
    speed_polar_(cx, cy, 2.5f, a + SPEED_TEST_PI / 2.0f, &bx1, &by1);
    speed_polar_(cx, cy, 2.5f, a - SPEED_TEST_PI / 2.0f, &bx2, &by2);
    poom_arduboy_fill_triangle(tx, ty, bx1, by1, bx2, by2, WHITE);
    poom_arduboy_draw_circle(cx, cy, 3, WHITE);
    poom_arduboy_draw_pixel(cx, cy, BLACK);
}

/* Area graph scaled to its own peak: solid top edge, dithered fill. */
static void speed_draw_area_(int16_t x, int16_t y, int16_t w, int16_t h,
                             const float *v, uint16_t n, float reveal)
{
    float peak = 0.5f;

    poom_arduboy_draw_fast_hline(x, (int16_t)(y + h - 1), w, WHITE);
    if(n == 0U)
    {
        return;
    }
    for(uint16_t i = 0U; i < n; i++)
    {
        if(v[i] > peak)
        {
            peak = v[i];
        }
    }
    const int16_t cols = (int16_t)lroundf((float)w * speed_clampf_(reveal, 0.0f, 1.0f));
    for(int16_t c = 0; c < cols; c++)
    {
        const uint16_t idx = (uint16_t)(((uint32_t)c * n) / (uint32_t)w);
        int16_t bh = (int16_t)lroundf((v[idx] / peak) * (float)(h - 1));
        if(bh < 1)
        {
            bh = 1;
        }
        poom_arduboy_draw_pixel((int16_t)(x + c), (int16_t)(y + h - 1 - bh), WHITE);
        for(int16_t row = (int16_t)(h - bh); row < (int16_t)(h - 1); row++)
        {
            if(((c + row) % 2) == 0)
            {
                poom_arduboy_draw_pixel((int16_t)(x + c), (int16_t)(y + row), WHITE);
            }
        }
    }
}

/* =========================================================================
 * Screens
 * ========================================================================= */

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
    speed_frame_("SPEED TEST", "JOIN", "BACK");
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

static void speed_draw_join_(void)
{
    char ssid[22];

    poom_arduboy_clear();
    speed_draw_wifi_icon_(64, 28, (s_frame / 5U) % 4U, 5U);
    (void)snprintf(ssid, sizeof(ssid), "%.20s", s_ssid);
    speed_text_((int16_t)(64 - (int16_t)strlen(ssid) * 3), 32, ssid);
    speed_tiny_center_(64, 43, s_joined ? "FINDING SERVER" : "CONNECTING");
    for(unsigned i = 0U; i < 3U; i++)
    {
        const int16_t dy = (((s_frame / 3U) % 3U) == i) ? 0 : 1;
        poom_arduboy_fill_rect((int16_t)(59 + (int16_t)i * 4), (int16_t)(50 + dy), 2, 2, WHITE);
    }
    speed_frame_("SPEED TEST", NULL, "BACK");
}

/* Shortens a provider name for the small screen: drops a trailing company
 * form such as "Corporation Ltd" or "Pty Limited" and anything after a comma. */
static void speed_short_isp_(char *out, size_t out_len, const char *in)
{
    static const char *const cuts[] = {
        ",", " Corporation", " Corp", " Pty", " Ltd", " Limited", " Inc", " LLC",
        " L.L.C", " GmbH", " S.A", " B.V", " Co.", " Company",
    };
    (void)snprintf(out, out_len, "%s", (in != NULL) ? in : "");
    for(size_t i = 0U; i < (sizeof(cuts) / sizeof(cuts[0])); i++)
    {
        char *hit = strstr(out, cuts[i]);
        if((hit != NULL) && (hit != out))
        {
            *hit = '\0';
        }
    }
}

/* Bottom bar of the GO screen: provider on the left, server on the right. */
static void speed_draw_info_bar_(int16_t y)
{
    char name[48];
    char isp[20];
    char ssid[20];
    char code[8];
    char city[12];
    char where[24];

    speed_short_isp_(name, sizeof(name), s_info.isp);
    speed_tiny_copy_(isp, sizeof(isp), (name[0] != '\0') ? name : "UNKNOWN ISP", 13U);
    speed_tiny_copy_(ssid, sizeof(ssid), s_ssid, 13U);
    speed_tiny_copy_(city, sizeof(city), (s_info.city[0] != '\0') ? s_info.city : "AUTO", 8U);
    speed_tiny_copy_(code, sizeof(code), s_info.iata, 4U);
    (void)snprintf(where, sizeof(where), "%.8s%s%.4s", city, (code[0] != '\0') ? " " : "", code);

    poom_arduboy_draw_fast_hline(0, (int16_t)(y - 2), ARDUBOY_WIDTH, WHITE);
    poom_arduboy_draw_fast_vline(63, (int16_t)(y - 1), (int16_t)(ARDUBOY_HEIGHT - y + 1), WHITE);
    /* left: provider */
    poom_arduboy_draw_circle(3, (int16_t)(y + 1), 1, WHITE);
    poom_arduboy_draw_fast_hline(1, (int16_t)(y + 4), 5, WHITE);
    speed_tiny_(8, y, isp);
    speed_tiny_(8, (int16_t)(y + 7), ssid);
    /* right: server */
    poom_arduboy_draw_circle(68, (int16_t)(y + 2), 2, WHITE);
    poom_arduboy_draw_fast_hline(66, (int16_t)(y + 2), 5, WHITE);
    speed_tiny_(73, y, "CLOUDFLARE");
    speed_tiny_(73, (int16_t)(y + 7), where);
}

static void speed_draw_ready_(void)
{
    const float t = (float)s_frame * ((float)SPEED_TEST_FRAME_MS / 1000.0f);
    const int16_t cx = 64;
    const int16_t cy = 23;
    int16_t x;
    int16_t y;

    poom_arduboy_clear();
    /* Halo that grows out of the GO button and thins out as it goes. */
    const float pulse = fmodf(t * 0.8f, 1.0f);
    const float hr = 19.0f + pulse * 7.0f;
    const int every = 1 + (int)(pulse * 4.0f);
    int k = 0;
    for(int deg = 0; deg < 360; deg += 6)
    {
        if((k++ % every) != 0)
        {
            continue;
        }
        speed_polar_(cx, cy, hr, (float)deg * SPEED_TEST_PI / 180.0f, &x, &y);
        if((y > 0) && (y < 45))
        {
            poom_arduboy_draw_pixel(x, y, WHITE);
        }
    }
    poom_arduboy_draw_circle(cx, cy, 17, WHITE);
    poom_arduboy_draw_circle(cx, cy, 16, WHITE);
    poom_arduboy_draw_circle(cx, cy, 14, WHITE);
    speed_big_text_((int16_t)(cx - 11), (int16_t)(cy - 7), "GO");
    speed_tiny_(1, 1, "A:GO");
    speed_tiny_right_(127, 1, "B:BACK");
    speed_draw_info_bar_(49);
}

/* Top stat row: PING ms | DOWN Mbps | UP Mbps. The running column's label
 * blinks inverted; finished ones show their number. */
static void speed_draw_stat_row_(uint8_t phase)
{
    static const int16_t col_x[3] = {0, 43, 86};
    char num[24];

    for(uint8_t i = 0U; i < 3U; i++)
    {
        const int16_t x = col_x[i];
        const uint8_t step = (uint8_t)(SPEED_PH_PING + i);
        const bool running = (phase == step);
        bool have = false;

        if(i == 0U)
        {
            speed_ping_icon_((int16_t)(x + 1), 0);
            speed_tiny_((int16_t)(x + 9), 0, "PING");
            speed_tiny_right_((int16_t)(x + 40), 0, "MS");
            have = s_run.have_ping;
            (void)snprintf(num, sizeof(num), "%u", (unsigned)s_run.ping_ms);
        }
        else
        {
            speed_arrow_((int16_t)(x + 2), 0, i == 1U);
            speed_tiny_((int16_t)(x + 9), 0, (i == 1U) ? "DOWN" : "UP");
            speed_tiny_right_((int16_t)(x + 41), 0, "MBPS");
            have = (i == 1U) ? s_run.have_down : s_run.have_up;
            speed_fmt_mbps_(num, sizeof(num), (i == 1U) ? s_run.down_mbps : s_run.up_mbps);
        }
        if(running && ((s_frame / 5U) % 2U == 0U))
        {
            poom_arduboy_fill_rect(x, 0, 42, 6, INVERT);
        }

        if(have)
        {
            speed_text_((int16_t)(x + 2), 6, num);
        }
        else if(running)
        {
            const unsigned d = (s_frame / 3U) % 3U;
            for(unsigned j = 0U; j < 3U; j++)
            {
                poom_arduboy_fill_rect((int16_t)(x + 3 + (int16_t)j * 5), (j == d) ? 8 : 9, 3, 1, WHITE);
            }
        }
        else
        {
            speed_tiny_((int16_t)(x + 3), 8, "--");
        }
    }
    poom_arduboy_draw_fast_vline(42, 0, 13, WHITE);
    poom_arduboy_draw_fast_vline(85, 0, 13, WHITE);
}

static void speed_draw_run_(void)
{
    const uint8_t phase = s_run.phase;
    const float t = (float)s_frame * ((float)SPEED_TEST_FRAME_MS / 1000.0f);
    const int16_t cx = 64;
    const int16_t cy = 40;
    float target = 0.0f;
    char num[24];

    poom_arduboy_clear();
    speed_draw_stat_row_(phase);

    if((phase == SPEED_PH_DOWN) || (phase == SPEED_PH_UP))
    {
        target = speed_dial_frac_(s_run.live);
        target += 0.006f * sinf(t * 23.0f); /* a little needle shiver */
    }
    else if(phase == SPEED_PH_PING)
    {
        target = 0.03f + 0.03f * (0.5f + 0.5f * sinf(t * 5.0f));
    }
    s_needle += (target - s_needle) * 0.22f;
    speed_draw_dial_(cx, cy, 20, s_needle);

    if(s_cancel)
    {
        speed_tiny_center_(cx, 52, "STOPPING");
        return;
    }
    if((phase == SPEED_PH_PING) && (s_run.sample_count > 0U))
    {
        (void)snprintf(num, sizeof(num), "%u", (unsigned)(s_run.live + 0.5f));
    }
    else if((phase == SPEED_PH_DOWN) || (phase == SPEED_PH_UP))
    {
        speed_fmt_mbps_(num, sizeof(num), s_run.live);
    }
    else
    {
        (void)snprintf(num, sizeof(num), "--");
    }
    /* Live number under the hub. */
    const int16_t w = (int16_t)(strlen(num) * 12U);
    speed_big_text_((int16_t)(cx - w / 2), 46, num);

    if(phase == SPEED_PH_PING)
    {
        speed_ping_icon_(14, 58);
        speed_tiny_(108, 58, "MS");
    }
    else
    {
        speed_arrow_(15, 58, phase != SPEED_PH_UP);
        if(s_run.streams_live > 0U)
        {
            char conn[8];
            (void)snprintf(conn, sizeof(conn), "%uX", (unsigned)s_run.streams_live);
            speed_tiny_(24, 58, conn);
        }
        speed_tiny_(108, 58, "MBPS");
    }
}

static void speed_play_chime_(void)
{
    const poom_buz_theme_event_t notes[4] = {
        {1047U, 70U}, {1319U, 70U}, {1568U, 90U}, {2093U, 160U},
    };
    poom_buz_theme_stop();
    (void)poom_buz_theme_play_events(notes, 4U, 15U);
}

static void speed_fmt_ms_(char *out, size_t out_len, uint32_t ms)
{
    if(ms == 0U)
    {
        (void)snprintf(out, out_len, "--");
    }
    else
    {
        (void)snprintf(out, out_len, "%u", (unsigned)ms);
    }
}

static void speed_draw_result_main_(float ease, float reveal)
{
    char num[24];

    /* Two columns: DOWNLOAD | UPLOAD, each label, big number, area graph. */
    speed_arrow_(1, 0, true);
    speed_tiny_(8, 0, "DOWNLOAD");
    speed_tiny_right_(62, 0, "MBPS");
    speed_arrow_(66, 0, false);
    speed_tiny_(73, 0, "UPLOAD");
    speed_tiny_right_(127, 0, "MBPS");

    speed_fmt_mbps_(num, sizeof(num), s_run.down_mbps * ease);
    speed_big_text_(2, 8, num);
    speed_fmt_mbps_(num, sizeof(num), (s_run.up_mbps < 0.0f) ? -1.0f : (s_run.up_mbps * ease));
    speed_big_text_(67, 8, num);

    speed_draw_area_(1, 26, 61, 14, s_run.down_samples, s_run.down_count, reveal);
    speed_draw_area_(66, 26, 61, 14, s_run.up_samples, s_run.up_count, reveal);
    poom_arduboy_draw_fast_vline(64, 0, 40, WHITE);

    /* Latency row: PING idle, then under download and under upload; jitter. */
    speed_ping_icon_(1, 43);
    speed_tiny_(9, 43, "PING MS");
    speed_tiny_right_(127, 43, "JITTER MS");
    (void)snprintf(num, sizeof(num), "%u", (unsigned)s_run.ping_ms);
    speed_text_(2, 50, num);
    speed_arrow_(28, 51, true);
    speed_fmt_ms_(num, sizeof(num), s_run.lat_down_ms);
    speed_tiny_(35, 51, num);
    speed_arrow_(54, 51, false);
    speed_fmt_ms_(num, sizeof(num), s_run.lat_up_ms);
    speed_tiny_(61, 51, num);
    (void)snprintf(num, sizeof(num), "%u", (unsigned)s_run.jitter_ms);
    speed_text_((int16_t)(127 - (int16_t)strlen(num) * 6), 50, num);

    poom_arduboy_draw_fast_hline(0, 58, ARDUBOY_WIDTH, WHITE);
    speed_tiny_(0, 59, "A:AGAIN");
    speed_tiny_center_(64, 59, "R:DETAILS");
    speed_tiny_right_(127, 59, "B:BACK");
}

static void speed_draw_result_details_(void)
{
    char a[28];
    char b[8];
    char line[40];

    speed_text_(2, 1, "DETAILS");
    speed_tiny_right_(126, 2, "POOM SPEED");
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 9, INVERT);

    speed_tiny_(2, 12, "ISP");
    {
        char name[48];
        speed_short_isp_(name, sizeof(name), s_info.isp);
        speed_tiny_copy_(a, sizeof(a), (name[0] != '\0') ? name : "UNKNOWN", 23U);
    }
    speed_tiny_(34, 12, a);

    speed_tiny_(2, 20, "SERVER");
    speed_tiny_copy_(a, sizeof(a), (s_info.city[0] != '\0') ? s_info.city : "CLOUDFLARE", 16U);
    speed_tiny_copy_(b, sizeof(b), s_info.iata, 4U);
    (void)snprintf(line, sizeof(line), "%.16s%s%.4s", a, (b[0] != '\0') ? " " : "", b);
    speed_tiny_(34, 20, line);

    speed_tiny_(2, 28, "WI-FI");
    speed_tiny_copy_(a, sizeof(a), s_ssid, 23U);
    speed_tiny_(34, 28, a);

    speed_tiny_(2, 36, "SIGNAL");
    if(s_info.channel != 0U)
    {
        (void)snprintf(line, sizeof(line), "%s CH%u %dDBM",
                       (s_info.channel > 14U) ? "5GHZ" : "2.4GHZ",
                       (unsigned)s_info.channel, (int)s_info.rssi);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "--");
    }
    speed_tiny_(34, 36, line);

    speed_tiny_(2, 44, "TEST");
    (void)snprintf(line, sizeof(line), "%uDN %uUP CONN CA:%s",
                   (unsigned)s_run.down_streams, (unsigned)s_run.up_streams,
                   s_use_own_roots ? "APP" : "FW");
    speed_tiny_(34, 44, line);

    poom_arduboy_draw_fast_hline(0, 58, ARDUBOY_WIDTH, WHITE);
    speed_tiny_(0, 59, "A:AGAIN");
    speed_tiny_center_(64, 59, "L:RESULTS");
    speed_tiny_right_(127, 59, "B:BACK");
}

static void speed_draw_result_(void)
{
    const int64_t ms = (speed_now_us_() - s_result_t0) / 1000LL;
    const float p = speed_clampf_((float)ms / 900.0f, 0.0f, 1.0f);
    const float ease = 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p);
    const float reveal = speed_clampf_((float)ms / 1200.0f, 0.0f, 1.0f);

    poom_arduboy_clear();
    if(s_result_page == 0U)
    {
        speed_draw_result_main_(ease, reveal);
    }
    else
    {
        speed_draw_result_details_();
    }
    if(!s_chimed && (ms >= 900LL))
    {
        s_chimed = true;
        speed_play_chime_();
    }
}

static void speed_fmt_ip_(char *out, size_t out_len, uint32_t addr)
{
    if(addr == 0U)
    {
        (void)snprintf(out, out_len, "NONE");
        return;
    }
    /* lwIP keeps IPv4 addresses in network order: first octet in the low byte. */
    (void)snprintf(out, out_len, "%u.%u.%u.%u",
                   (unsigned)(addr & 0xFFU), (unsigned)((addr >> 8) & 0xFFU),
                   (unsigned)((addr >> 16) & 0xFFU), (unsigned)((addr >> 24) & 0xFFU));
}

/* Plain-words reason for an internet-check failure, two short lines. */
static void speed_net_reason_(const char **l1, const char **l2, char *detail, size_t detail_len)
{
    detail[0] = '\0';
    switch((speed_test_net_t)s_diag.kind)
    {
        case SPEED_NET_NO_DNS_SERVER:
            *l1 = "No DNS server";
            *l2 = "from the router.";
            break;
        case SPEED_NET_DNS:
            *l1 = "DNS lookup of";
            *l2 = "server failed.";
            break;
        case SPEED_NET_CLOCK:
            *l1 = "Clock not set,";
            *l2 = "secure link fails";
            break;
        case SPEED_NET_CERT:
            *l1 = "Server cert";
            *l2 = "rejected.";
            (void)snprintf(detail, detail_len, "CERT %X", (unsigned)s_diag.tls_flags);
            break;
        case SPEED_NET_TIMEOUT:
            *l1 = "Server didn't";
            *l2 = "answer in time.";
            break;
        case SPEED_NET_HTTP:
            *l1 = "Server said no.";
            *l2 = "";
            (void)snprintf(detail, detail_len, "HTTP %d", s_diag.http_status);
            break;
        case SPEED_NET_MEM:
            *l1 = "Out of memory";
            *l2 = "for HTTPS.";
            break;
        default:
            *l1 = "Couldn't reach";
            *l2 = "test server.";
            if(s_diag.tls_code != 0)
            {
                (void)snprintf(detail, detail_len, "TLS -%X", (unsigned)((s_diag.tls_code < 0) ? -s_diag.tls_code : s_diag.tls_code));
            }
            break;
    }
}

static void speed_draw_error_(void)
{
    const char *l1 = "Test failed.";
    const char *l2 = "";
    char detail[32];
    char ssid[22];
    char ip[20];
    char line[40];

    detail[0] = '\0';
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
            speed_net_reason_(&l1, &l2, detail, sizeof(detail));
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

    poom_arduboy_clear();
    speed_text_(4, 10, l1);
    speed_text_(4, 19, l2);
    if(s_run.error == (uint8_t)SPEED_ERR_NET)
    {
        /* Network facts so the failure can be traced. */
        speed_fmt_ip_(ip, sizeof(ip), s_diag.ip);
        (void)snprintf(line, sizeof(line), "IP  %s", ip);
        speed_tiny_(4, 29, line);
        speed_fmt_ip_(ip, sizeof(ip), s_diag.gw);
        (void)snprintf(line, sizeof(line), "GW  %s", ip);
        speed_tiny_(4, 36, line);
        speed_fmt_ip_(ip, sizeof(ip), s_diag.dns);
        (void)snprintf(line, sizeof(line), "DNS %s", ip);
        speed_tiny_(4, 43, line);
        if(detail[0] != '\0')
        {
            speed_tiny_right_(124, 29, detail);
        }
        speed_tiny_right_(124, 36, s_diag.http_plain_ok ? "HTTP OK" : "HTTP NO");
        speed_tiny_right_(124, 43, s_diag.clock_ok ? "CLOCK OK" : "NO CLOCK");
        char codes[64];
        (void)snprintf(codes, sizeof(codes), "E%X T%X C-%X F%X S%d",
                       (unsigned)s_diag.err, (unsigned)s_diag.tls_err,
                       (unsigned)((s_diag.tls_code < 0) ? -s_diag.tls_code : s_diag.tls_code),
                       (unsigned)s_diag.tls_flags, s_diag.sock_errno);
        speed_tiny_(4, 50, codes);
    }
    else
    {
        (void)snprintf(ssid, sizeof(ssid), "%.20s", s_ssid);
        speed_text_(4, 36, ssid);
    }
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
                speed_start_job_(SPEED_JOB_JOIN);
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
        case SPEED_UI_JOIN:
        case SPEED_UI_RUN:
            if(button == BTN_B)
            {
                s_cancel = true; /* worker notices at its next read or write */
            }
            break;
        case SPEED_UI_READY:
            if(button == BTN_A)
            {
                speed_start_job_(SPEED_JOB_TEST);
            }
            else if(button == BTN_B)
            {
                s_ui = SPEED_UI_PICK;
            }
            break;
        case SPEED_UI_RESULT:
            if(button == BTN_A)
            {
                speed_start_job_(SPEED_JOB_TEST);
            }
            else if(button == BTN_B)
            {
                s_ui = SPEED_UI_READY;
            }
            else if((button == BTN_RIGHT) || (button == BTN_LEFT) ||
                    (button == BTN_UP) || (button == BTN_DOWN))
            {
                s_result_page = (uint8_t)(s_result_page ^ 1U);
            }
            break;
        case SPEED_UI_ERROR:
            if(button == BTN_A)
            {
                s_joined = false;
                speed_start_job_(SPEED_JOB_JOIN);
            }
            else if(button == BTN_B)
            {
                s_ui = SPEED_UI_PICK;
            }
            break;
        default:
            break;
    }
}

static void speed_after_job_(void)
{
    const speed_test_err_t err = (speed_test_err_t)s_run.error;

    if(err == SPEED_ERR_CANCEL)
    {
        s_ui = (s_ui == SPEED_UI_RUN) ? SPEED_UI_READY : SPEED_UI_PICK;
    }
    else if(err != SPEED_ERR_NONE)
    {
        s_ui = SPEED_UI_ERROR;
    }
    else if(s_ui == SPEED_UI_JOIN)
    {
        s_ui = SPEED_UI_READY;
    }
    else
    {
        s_ui = SPEED_UI_RESULT;
        s_result_t0 = speed_now_us_();
    }
    s_cancel = false;
}

static void speed_cleanup_(void)
{
    s_cancel = true;
    s_probe_run = false;
    /* Workers stop within one HTTP timeout; wait so they never touch
     * Wi-Fi or freed buffers after the app has gone. */
    for(unsigned i = 0U; i < SPEED_TEST_STREAMS_CAP; i++)
    {
        s_streams[i].run = false;
    }
    for(unsigned i = 0U; (s_worker_running || s_probe_alive || (speed_streams_alive_() > 0U)) && (i < 200U); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100U));
    }
    for(unsigned i = 0U; !speed_streams_parked_() && (i < 20U); i++)
    {
        speed_streams_reap_();
        if(!speed_streams_parked_())
        {
            vTaskDelay(pdMS_TO_TICKS(10U));
        }
    }
    if(s_buttons_subscribed)
    {
        (void)poom_sbus_unsubscribe_cb("input/button", speed_button_cb_, s_sbus_user);
        s_buttons_subscribed = false;
    }
    if(!s_worker_running && !s_probe_alive && (speed_streams_alive_() == 0U))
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

        if(((s_ui == SPEED_UI_RUN) || (s_ui == SPEED_UI_JOIN)) && s_run.finished && !s_worker_running)
        {
            speed_after_job_();
        }

        switch(s_ui)
        {
            case SPEED_UI_PICK:
                speed_draw_pick_();
                break;
            case SPEED_UI_EMPTY:
                speed_draw_empty_();
                break;
            case SPEED_UI_JOIN:
                speed_draw_join_();
                break;
            case SPEED_UI_READY:
                speed_draw_ready_();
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
    s_use_own_roots = false;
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
