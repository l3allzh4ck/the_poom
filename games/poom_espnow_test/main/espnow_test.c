/*
 * SPDX-License-Identifier: MIT
 *
 * POOM ESP-NOW link test (standalone GAME SLOT image).
 *
 * Load the same .bin on two POOMs. Each one broadcasts a small PING every
 * few hundred ms on Wi-Fi channel 1. The other POOM answers with a PONG,
 * so each screen shows packets sent, packets heard, replies and round-trip time.
 *
 * Buttons:
 *   UP / DOWN   faster / slower sending
 *   A           pause or resume sending
 *   RIGHT       reset the counters
 *   hold B 1 s  switch Wi-Fi off and go back to the POOM menu
 *
 * Going back is a restart: the game lives in its own slot (ota_1) and the
 * POOM bootloader starts the main firmware (ota_0) on the next boot.
 * The LEFT + A + B exit combo of the main firmware also still works.
 */

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "heap_memory_layout.h"
#include "nvs_flash.h"

#include "Arduboy2.h"
#include "bsp_pong.h"

/* ------------------------------------------------------------------------- */
/* Keep the LP-core exit watcher of the main firmware alive.                  */
/* The watcher loop sits at the top of LP RAM. Wi-Fi allocates a lot, so keep  */
/* this game's heap out of that window, exactly like the main firmware does.   */
/* ------------------------------------------------------------------------- */
#define POOM_LPW_WINDOW_START 0x50003E00u
#define POOM_LPW_WINDOW_END   0x50003FC0u
SOC_RESERVE_MEMORY_REGION(POOM_LPW_WINDOW_START, POOM_LPW_WINDOW_END, poom_lpw_window_game);

/* ------------------------------------------------------------------------- */

#define ESPNOW_CHANNEL      (1)
#define PKT_MAGIC           (0x504D4E54u) /* "PMNT" */
#define PKT_PING            (1)
#define PKT_PONG            (2)
#define RTT_AVG_COUNT       (16)
#define EXIT_HOLD_MS        (1000)

typedef struct __attribute__((packed))
{
    uint32_t magic;
    uint8_t  type;
    uint8_t  target[6];  /* PONG: MAC of the POOM that sent the PING */
    uint32_t seq;
    int64_t  t_send_us;  /* sender's clock, echoed back in the PONG */
} pkt_t;

typedef struct
{
    uint8_t  src[6];
    int8_t   rssi;
    pkt_t    pkt;
} rx_evt_t;

static const uint8_t s_bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static uint8_t s_my_mac[6];
static QueueHandle_t s_rx_queue;

static atomic_uint s_tx_ok;
static atomic_uint s_tx_fail;

static uint32_t s_seq;
static uint32_t s_pings_sent;
static uint32_t s_pings_heard;
static uint32_t s_pongs_heard;
static uint8_t  s_peer_mac[6];
static bool     s_have_peer;
static int8_t   s_peer_rssi;
static uint32_t s_rtt_last_us;
static uint32_t s_rtt_min_us = UINT32_MAX;
static uint32_t s_rtt_hist[RTT_AVG_COUNT];
static uint32_t s_rtt_n;
static uint32_t s_period_ms = 200;
static bool     s_paused;
static bool     s_wifi_up;

/* ------------------------------------------------------------------------- */
/* Buttons (active low, internal pull-ups, inputs only).                      */
/* ------------------------------------------------------------------------- */

static const gpio_num_t s_btn_pins[] = {
    PIN_NUM_UP, PIN_NUM_DOWN, PIN_NUM_LEFT, PIN_NUM_RIGHT, PIN_NUM_A, PIN_NUM_B,
};
enum { BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_A, BTN_B, BTN_COUNT };

static void buttons_init(void)
{
    uint64_t mask = 0;
    for (int i = 0; i < BTN_COUNT; i++) {
        mask |= (1ULL << s_btn_pins[i]);
    }
    const gpio_config_t cfg = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_config(&cfg);
}

static bool btn_down(int b)
{
    return gpio_get_level(s_btn_pins[b]) == 0;
}

/* ------------------------------------------------------------------------- */
/* ESP-NOW                                                                    */
/* ------------------------------------------------------------------------- */

static void on_send(const esp_now_send_info_t *tx_info, esp_now_send_status_t status)
{
    (void)tx_info;
    if (status == ESP_NOW_SEND_SUCCESS) {
        atomic_fetch_add(&s_tx_ok, 1);
    } else {
        atomic_fetch_add(&s_tx_fail, 1);
    }
}

static void on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if ((info == NULL) || (data == NULL) || (len != (int)sizeof(pkt_t))) {
        return;
    }
    rx_evt_t evt;
    memcpy(evt.src, info->src_addr, 6);
    evt.rssi = (info->rx_ctrl != NULL) ? (int8_t)info->rx_ctrl->rssi : 0;
    memcpy(&evt.pkt, data, sizeof(pkt_t));
    if (evt.pkt.magic != PKT_MAGIC) {
        return;
    }
    (void)xQueueSend(s_rx_queue, &evt, 0);
}

static esp_err_t wifi_espnow_start(void)
{
    esp_err_t err = nvs_flash_init();
    if ((err != ESP_OK) && (err != ESP_ERR_NVS_NO_FREE_PAGES) && (err != ESP_ERR_NVS_NEW_VERSION_FOUND)) {
        /* Wi-Fi can still run; PHY calibration just is not cached. */
    }

    err = esp_event_loop_create_default();
    if ((err != ESP_OK) && (err != ESP_ERR_INVALID_STATE)) {
        return err;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 0; /* do not touch the POOM's saved Wi-Fi settings */
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) {
        return err;
    }
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        return err;
    }
    s_wifi_up = true;
#if CONFIG_SOC_WIFI_SUPPORT_5G
    (void)esp_wifi_set_band_mode(WIFI_BAND_MODE_2G_ONLY);
#endif
    err = esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
    if (err != ESP_OK) {
        return err;
    }
    (void)esp_wifi_get_mac(WIFI_IF_STA, s_my_mac);

    err = esp_now_init();
    if (err != ESP_OK) {
        return err;
    }
    (void)esp_now_register_send_cb(on_send);
    (void)esp_now_register_recv_cb(on_recv);

    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, s_bcast, 6);
    peer.channel = ESPNOW_CHANNEL;
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    return esp_now_add_peer(&peer);
}

static void wifi_espnow_stop(void)
{
    (void)esp_now_unregister_recv_cb();
    (void)esp_now_unregister_send_cb();
    (void)esp_now_deinit();
    if (s_wifi_up) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        s_wifi_up = false;
    }
}

static void send_pkt(uint8_t type, const uint8_t *target, uint32_t seq, int64_t t_send_us)
{
    pkt_t p = {0};
    p.magic = PKT_MAGIC;
    p.type = type;
    if (target != NULL) {
        memcpy(p.target, target, 6);
    }
    p.seq = seq;
    p.t_send_us = t_send_us;
    if (esp_now_send(s_bcast, (const uint8_t *)&p, sizeof(p)) != ESP_OK) {
        atomic_fetch_add(&s_tx_fail, 1);
    }
}

static void handle_rx(const rx_evt_t *e)
{
    if (memcmp(e->src, s_my_mac, 6) == 0) {
        return;
    }
    memcpy(s_peer_mac, e->src, 6);
    s_have_peer = true;
    s_peer_rssi = e->rssi;

    if (e->pkt.type == PKT_PING) {
        s_pings_heard++;
        send_pkt(PKT_PONG, e->src, e->pkt.seq, e->pkt.t_send_us);
    } else if ((e->pkt.type == PKT_PONG) && (memcmp(e->pkt.target, s_my_mac, 6) == 0)) {
        const int64_t rtt = esp_timer_get_time() - e->pkt.t_send_us;
        if ((rtt > 0) && (rtt < 5000000)) {
            s_pongs_heard++;
            s_rtt_last_us = (uint32_t)rtt;
            if (s_rtt_last_us < s_rtt_min_us) {
                s_rtt_min_us = s_rtt_last_us;
            }
            s_rtt_hist[s_rtt_n % RTT_AVG_COUNT] = s_rtt_last_us;
            s_rtt_n++;
        }
    }
}

static void reset_counters(void)
{
    s_pings_sent = 0;
    s_pings_heard = 0;
    s_pongs_heard = 0;
    s_rtt_last_us = 0;
    s_rtt_min_us = UINT32_MAX;
    s_rtt_n = 0;
    atomic_store(&s_tx_ok, 0);
    atomic_store(&s_tx_fail, 0);
}

static uint32_t rtt_avg_us(void)
{
    const uint32_t n = (s_rtt_n < RTT_AVG_COUNT) ? s_rtt_n : RTT_AVG_COUNT;
    if (n == 0) {
        return 0;
    }
    uint64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        sum += s_rtt_hist[i];
    }
    return (uint32_t)(sum / n);
}

/* ------------------------------------------------------------------------- */
/* Screen                                                                     */
/* ------------------------------------------------------------------------- */

static void line(int row, const char *text)
{
    poom_arduboy_set_cursor(0, (int16_t)(row * 8));
    (void)poom_arduboy_print(text);
}

static void fmt_ms(char *out, size_t len, uint32_t us)
{
    snprintf(out, len, "%lu.%lu", (unsigned long)(us / 1000U), (unsigned long)((us % 1000U) / 100U));
}

static void draw(void)
{
    char buf[32];
    char a[12];
    char b[12];

    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);

    snprintf(buf, sizeof(buf), "ESP-NOW %02X%02X %s",
             s_my_mac[4], s_my_mac[5], s_paused ? "PAUSE" : "");
    line(0, buf);

    if (s_have_peer) {
        snprintf(buf, sizeof(buf), "PEER %02X%02X %ddBm", s_peer_mac[4], s_peer_mac[5], s_peer_rssi);
    } else {
        snprintf(buf, sizeof(buf), "PEER: searching...");
    }
    line(1, buf);

    snprintf(buf, sizeof(buf), "SENT %lu  FAIL %u", (unsigned long)s_pings_sent,
             atomic_load(&s_tx_fail));
    line(2, buf);
    snprintf(buf, sizeof(buf), "HEARD %lu", (unsigned long)s_pings_heard);
    line(3, buf);

    const uint32_t pct = (s_pings_sent > 0) ? (s_pongs_heard * 100U / s_pings_sent) : 0;
    snprintf(buf, sizeof(buf), "REPLIES %lu (%lu%%)", (unsigned long)s_pongs_heard, (unsigned long)pct);
    line(4, buf);

    if (s_rtt_n > 0) {
        fmt_ms(a, sizeof(a), s_rtt_last_us);
        fmt_ms(b, sizeof(b), rtt_avg_us());
        snprintf(buf, sizeof(buf), "RTT %s AVG %s", a, b);
    } else {
        snprintf(buf, sizeof(buf), "RTT --");
    }
    line(5, buf);

    snprintf(buf, sizeof(buf), "EVERY %lums RAM %uK", (unsigned long)s_period_ms,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U));
    line(6, buf);
    line(7, "HOLD B: MENU");

    poom_arduboy_display();
}

static void draw_message(const char *l1, const char *l2)
{
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    line(2, l1);
    if (l2 != NULL) {
        line(4, l2);
    }
    poom_arduboy_display();
}

static void exit_to_menu(void)
{
    draw_message("WI-FI OFF...", NULL);
    wifi_espnow_stop();
    draw_message("BACK TO MENU", NULL);
    vTaskDelay(pdMS_TO_TICKS(400));
    /* The POOM bootloader already armed ota_0 for this boot, so a restart
     * lands in the main firmware. */
    esp_restart();
}

/* ------------------------------------------------------------------------- */

void app_main(void)
{
    buttons_init();
    poom_arduboy_begin();
    draw_message("ESP-NOW TEST", "STARTING WI-FI");

    s_rx_queue = xQueueCreate(16, sizeof(rx_evt_t));
    const esp_err_t err = (s_rx_queue != NULL) ? wifi_espnow_start() : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        char msg[24];
        snprintf(msg, sizeof(msg), "ERR %s", esp_err_to_name(err));
        draw_message("WI-FI FAILED", msg);
        vTaskDelay(pdMS_TO_TICKS(3000));
        exit_to_menu();
    }

    /* Small random offset so two POOMs started together do not send in lockstep. */
    int64_t next_send_us = esp_timer_get_time() + (int64_t)(esp_random() % 200000U);
    int64_t next_draw_us = 0;
    int64_t b_down_since = -1;
    bool prev[BTN_COUNT] = {0};

    for (;;) {
        rx_evt_t evt;
        while (xQueueReceive(s_rx_queue, &evt, 0) == pdTRUE) {
            handle_rx(&evt);
        }

        const int64_t now = esp_timer_get_time();

        if (!s_paused && (now >= next_send_us)) {
            send_pkt(PKT_PING, NULL, ++s_seq, now);
            s_pings_sent++;
            next_send_us = now + (int64_t)s_period_ms * 1000;
        }

        bool cur[BTN_COUNT];
        for (int i = 0; i < BTN_COUNT; i++) {
            cur[i] = btn_down(i);
        }
        if (cur[BTN_UP] && !prev[BTN_UP] && (s_period_ms > 20)) {
            s_period_ms = (s_period_ms > 100) ? (s_period_ms - 50) : (s_period_ms - 10);
        }
        if (cur[BTN_DOWN] && !prev[BTN_DOWN] && (s_period_ms < 2000)) {
            s_period_ms = (s_period_ms >= 100) ? (s_period_ms + 50) : (s_period_ms + 10);
        }
        if (cur[BTN_A] && !prev[BTN_A]) {
            s_paused = !s_paused;
        }
        if (cur[BTN_RIGHT] && !prev[BTN_RIGHT]) {
            reset_counters();
        }
        if (cur[BTN_B]) {
            if (b_down_since < 0) {
                b_down_since = now;
            } else if ((now - b_down_since) >= (int64_t)EXIT_HOLD_MS * 1000) {
                exit_to_menu();
            }
        } else {
            b_down_since = -1;
        }
        memcpy(prev, cur, sizeof(prev));

        if (now >= next_draw_us) {
            draw();
            next_draw_us = now + 100000; /* 10 fps */
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
