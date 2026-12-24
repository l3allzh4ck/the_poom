/*
 * SPDX-License-Identifier: MIT
 *
 * HOT POTATO for two POOMs (standalone GAME SLOT image).
 *
 * One POOM starts with the potato. A throws it to the other POOM. A hidden
 * fuse (10 to 45 seconds) burns down; whoever is holding the potato when it
 * runs out loses. The POOM with the lower Wi-Fi address runs the game and
 * sends what to show to the other one over ESP-NOW on channel 1; the other
 * one sends its A presses back.
 *
 * LEDs: the POOM it blows up on flashes red, orange and yellow like a blast,
 * then glows like embers. The POOM that survives pulses green.
 *
 * Buttons: A plays / throws / starts the next round. B goes back to the title
 * (on the title, back to the POOM menu). Holding B for 1 s anywhere goes back
 * to the POOM menu, and so does the LEFT + A + B exit combo of the main
 * firmware. Going back is a restart into the main firmware (ota_0).
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_event.h"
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
#include "buzzer.h"
#include "i2c.h"
#include "oled_def.h"
#include "ws2812.h"

#include "hp_draw.h"
#include "hp_game.h"

/* Keep the LP-core exit watcher of the main firmware alive: its loop sits at
 * the top of LP RAM, so keep this game's heap out of that window. */
#define POOM_LPW_WINDOW_START 0x50003E00u
#define POOM_LPW_WINDOW_END   0x50003FC0u
SOC_RESERVE_MEMORY_REGION(POOM_LPW_WINDOW_START, POOM_LPW_WINDOW_END, poom_lpw_window_hotpotato);

#define FRAME_MS        (33U)
#define EXIT_HOLD_MS    (1000U)
#define OLED_FAST_HZ    (400000U)
#define LINK_TIMEOUT_MS (2000U)
#define HELLO_EVERY_MS  (150U)

uint32_t hp_rand_u32(void)
{
    return esp_random();
}

static uint32_t now_ms_(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

/* ---- Buttons ------------------------------------------------------------- */
/* Read every 4 ms; a change counts once it has been seen twice in a row. */

enum { BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_A, BTN_B, BTN_COUNT };
static const gpio_num_t s_btn_pins[BTN_COUNT] = {
    PIN_NUM_UP, PIN_NUM_DOWN, PIN_NUM_LEFT, PIN_NUM_RIGHT, PIN_NUM_A, PIN_NUM_B,
};
static volatile uint8_t s_held;
static volatile uint16_t s_press[BTN_COUNT];
static uint8_t s_raw_prev;

static void btn_poll_(void *arg)
{
    (void)arg;
    uint8_t raw = 0U;
    for (int i = 0; i < BTN_COUNT; ++i)
    {
        if (gpio_get_level(s_btn_pins[i]) == 0)
        {
            raw |= (uint8_t)(1U << i);
        }
    }
    const uint8_t stable = (uint8_t)~(raw ^ s_raw_prev);
    s_raw_prev = raw;
    const uint8_t old = s_held;
    const uint8_t now = (uint8_t)((old & (uint8_t)~stable) | (raw & stable));
    const uint8_t down = (uint8_t)(now & (uint8_t)~old);
    for (int i = 0; i < BTN_COUNT; ++i)
    {
        if (down & (1U << i))
        {
            s_press[i]++;
        }
    }
    s_held = now;
}

static void buttons_init_(void)
{
    uint64_t mask = 0;
    for (int i = 0; i < BTN_COUNT; i++)
    {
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
    const esp_timer_create_args_t targs = {.callback = btn_poll_, .name = "hp_btn"};
    esp_timer_handle_t t = NULL;
    if (esp_timer_create(&targs, &t) == ESP_OK)
    {
        (void)esp_timer_start_periodic(t, 4000);
    }
}

static inline bool held_(int b)
{
    return (s_held & (1U << b)) != 0U;
}

/* Presses since the last call, per button. */
static uint16_t s_seen[BTN_COUNT];
static uint16_t taps_(int b)
{
    const uint16_t p = s_press[b];
    const uint16_t n = (uint16_t)(p - s_seen[b]);
    s_seen[b] = p;
    return n;
}

static void taps_clear_(void)
{
    for (int i = 0; i < BTN_COUNT; ++i)
    {
        s_seen[i] = s_press[i];
    }
}

/* ---- Sound ----------------------------------------------------------------- */

enum { SFX_TICK = 1, SFX_GO, SFX_THROW, SFX_CATCH, SFX_BOOM, SFX_WIN };

static QueueHandle_t s_snd_q;

static void snd_task_(void *arg)
{
    (void)arg;
    uint8_t id;
    for (;;)
    {
        if (xQueueReceive(s_snd_q, &id, portMAX_DELAY) != pdTRUE)
        {
            continue;
        }
        switch (id)
        {
        case SFX_TICK:
            buzzer_tone(1000U, 40U);
            break;
        case SFX_GO:
            buzzer_tone(1600U, 100U);
            break;
        case SFX_THROW: /* rising whoosh */
            for (uint32_t f = 500U; f <= 1500U; f += 200U)
            {
                buzzer_tone(f, 12U);
            }
            break;
        case SFX_CATCH:
            buzzer_tone(1400U, 12U);
            buzzer_tone(900U, 20U);
            break;
        case SFX_BOOM:
            /* fizzing fuse while it shakes, then a rumbling blast */
            for (int i = 0; i < 70; ++i)
            {
                buzzer_tone((esp_random() & 1U) ? 2400U : 2900U, 8U);
            }
            for (int i = 0; i < 36; ++i)
            {
                const uint32_t top = 320U - (uint32_t)(i * 6);
                buzzer_tone(60U + (esp_random() % top), 20U);
            }
            break;
        case SFX_WIN:
            vTaskDelay(pdMS_TO_TICKS(HP_UHOH_MS));
            buzzer_tone(523U, 90U);
            buzzer_tone(659U, 90U);
            buzzer_tone(784U, 90U);
            buzzer_tone(1047U, 220U);
            break;
        default:
            break;
        }
    }
}

static void sound_init_(void)
{
    buzzer_init(PIN_NUM_BUZZER);
    s_snd_q = xQueueCreate(8, sizeof(uint8_t));
    if (s_snd_q != NULL)
    {
        (void)xTaskCreate(snd_task_, "hp_snd", 2048, NULL, 2, NULL);
    }
}

static void play_(uint8_t id)
{
    if (s_snd_q != NULL)
    {
        (void)xQueueSend(s_snd_q, &id, 0);
    }
}

/* ---- LEDs ------------------------------------------------------------------ */
/* The main loop says what to show; a small task animates it. */

enum { LED_OFF = 0, LED_BLAST, LED_WIN };

#define LED_BRIGHT (150U)

static ws2812_strip_t s_strip;
static bool s_led_ok;
static volatile uint8_t s_led_mode;
static volatile uint32_t s_led_t0;

static inline uint8_t u8_(float v)
{
    return (uint8_t)((v <= 0.0f) ? 0.0f : ((v >= 255.0f) ? 255.0f : v));
}

static inline float rnd01_(void)
{
    return (float)(esp_random() & 0xFFFFU) / 65535.0f;
}

static void led_blast_(uint32_t a)
{
    for (int i = 0; i < PIN_NUM_LEDS; ++i)
    {
        float r = 0.0f;
        float g = 0.0f;
        if (a < HP_UHOH_MS)
        {
            /* fuse: a red flicker that gets stronger */
            const float base = 20.0f + ((float)a * 0.25f);
            r = base * (0.4f + (0.6f * rnd01_()));
            g = r * 0.12f;
        }
        else if (a < HP_BURST_END_MS)
        {
            /* the bang: everything bright yellow, then orange */
            r = 255.0f;
            g = (a < 760U) ? 210.0f : 120.0f;
        }
        else if (a < 2300U)
        {
            /* fireball: each LED red, orange or yellow, dying down */
            const float f = 1.0f - ((float)(a - HP_BURST_END_MS) / 1400.0f);
            const float k = f * (0.35f + (0.65f * rnd01_()));
            static const float greens[3] = {0.0f, 90.0f, 190.0f};
            r = 255.0f * k;
            g = greens[esp_random() % 3U] * k;
        }
        else
        {
            /* embers: a slow dim red glow */
            const float w = 0.5f + (0.5f * sinf(((float)a / 400.0f) + ((float)i * 0.9f)));
            r = 10.0f + (22.0f * w);
            g = r * 0.15f;
        }
        ws2812_set_pixel(&s_strip, i, u8_(r), u8_(g), 0U, 0U);
    }
}

static void led_win_(uint32_t a)
{
    /* calm green breathing, once a second */
    const float w = 0.5f - (0.5f * cosf(6.2831853f * (float)(a % 1000U) / 1000.0f));
    const float v = 8.0f + (180.0f * w);
    for (int i = 0; i < PIN_NUM_LEDS; ++i)
    {
        ws2812_set_pixel(&s_strip, i, 0U, u8_(v), u8_(v * 0.12f), 0U);
    }
}

static void led_task_(void *arg)
{
    (void)arg;
    bool dark = false;
    for (;;)
    {
        const uint8_t mode = s_led_mode;
        const uint32_t now = now_ms_();
        const int32_t a = (int32_t)(now - s_led_t0);
        if ((mode == LED_OFF) || (a < 0))
        {
            if (!dark)
            {
                ws2812_clear(&s_strip);
                (void)ws2812_show(&s_strip);
                dark = true;
            }
        }
        else
        {
            if (mode == LED_BLAST)
            {
                led_blast_((uint32_t)a);
            }
            else
            {
                led_win_((uint32_t)a);
            }
            (void)ws2812_show(&s_strip);
            dark = false;
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

static void leds_init_(void)
{
    if (ws2812_init(&s_strip, PIN_NUM_WS2812, PIN_NUM_LEDS, false, 10 * 1000 * 1000) != ESP_OK)
    {
        return; /* the game still works without lights */
    }
    ws2812_set_brightness(&s_strip, LED_BRIGHT);
    ws2812_clear(&s_strip);
    (void)ws2812_show(&s_strip);
    s_led_ok = true;
    (void)xTaskCreate(led_task_, "hp_led", 2560, NULL, 3, NULL);
}

static void leds_set_(uint8_t mode, uint32_t t0)
{
    s_led_t0 = t0;
    s_led_mode = mode;
}

static void leds_off_now_(void)
{
    s_led_mode = LED_OFF;
    if (s_led_ok)
    {
        vTaskDelay(pdMS_TO_TICKS(40)); /* let the task finish its frame */
        ws2812_clear(&s_strip);
        (void)ws2812_show(&s_strip);
    }
}

/* ---- ESP-NOW link ------------------------------------------------------------ */

#define ESPNOW_CHANNEL (1)
#define PK_MAGIC (0x544F5048u) /* "HPOT" */
#define PK_VER   (1U)

enum { PK_HELLO = 1, PK_STATE = 2, PK_INPUT = 3, PK_BYE = 4 };

typedef struct __attribute__((packed))
{
    uint32_t magic;
    uint8_t type;
    uint8_t ver;
} pk_hdr_t;

typedef struct __attribute__((packed))
{
    pk_hdr_t h;
    uint16_t presses; /* A presses so far */
} pk_input_t;

typedef struct __attribute__((packed))
{
    pk_hdr_t h;
    uint8_t phase;
    uint8_t holder;
    uint8_t flying;
    uint8_t thrower;
    uint8_t loser;
    uint8_t round;
    uint8_t passes;
    uint16_t phase_age; /* ms */
    uint16_t flight_age;
} pk_state_t;

_Static_assert(sizeof(pk_state_t) <= 250, "ESP-NOW packet too big");

typedef struct
{
    uint8_t src[6];
    uint8_t len;
    uint8_t data[32];
} rx_evt_t;

static const uint8_t s_bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static uint8_t s_my_mac[6];
static uint8_t s_peer[6];
static bool s_wifi_up;
static QueueHandle_t s_rx_q;

static void on_recv_(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if ((info == NULL) || (data == NULL) || (len < (int)sizeof(pk_hdr_t)) || (len > 32))
    {
        return;
    }
    const pk_hdr_t *h = (const pk_hdr_t *)data;
    if ((h->magic != PK_MAGIC) || (h->ver != PK_VER))
    {
        return;
    }
    rx_evt_t e;
    memcpy(e.src, info->src_addr, 6);
    e.len = (uint8_t)len;
    memcpy(e.data, data, (size_t)len);
    (void)xQueueSend(s_rx_q, &e, 0);
}

static esp_err_t wifi_start_(void)
{
    if (s_wifi_up)
    {
        return ESP_OK;
    }
    if (s_rx_q == NULL)
    {
        s_rx_q = xQueueCreate(8, sizeof(rx_evt_t));
        if (s_rx_q == NULL)
        {
            return ESP_ERR_NO_MEM;
        }
    }
    esp_err_t err = esp_event_loop_create_default();
    if ((err != ESP_OK) && (err != ESP_ERR_INVALID_STATE))
    {
        return err;
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 0; /* do not touch the POOM's saved Wi-Fi settings */
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) return err;
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) return err;
    err = esp_wifi_start();
    if (err != ESP_OK) return err;
    s_wifi_up = true;
#if CONFIG_SOC_WIFI_SUPPORT_5G
    (void)esp_wifi_set_band_mode(WIFI_BAND_MODE_2G_ONLY);
#endif
    err = esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
    if (err != ESP_OK) return err;
    (void)esp_wifi_get_mac(WIFI_IF_STA, s_my_mac);
    err = esp_now_init();
    if (err != ESP_OK) return err;
    (void)esp_now_register_recv_cb(on_recv_);
    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, s_bcast, 6);
    peer.channel = ESPNOW_CHANNEL;
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    return esp_now_add_peer(&peer);
}

static void wifi_stop_(void)
{
    if (!s_wifi_up)
    {
        return;
    }
    (void)esp_now_unregister_recv_cb();
    (void)esp_now_deinit();
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
    s_wifi_up = false;
}

static void send_(const void *p, size_t len)
{
    if (s_wifi_up)
    {
        (void)esp_now_send(s_bcast, (const uint8_t *)p, len);
    }
}

static void hdr_(pk_hdr_t *h, uint8_t type)
{
    h->magic = PK_MAGIC;
    h->type = type;
    h->ver = PK_VER;
}

static void send_simple_(uint8_t type)
{
    pk_hdr_t p;
    hdr_(&p, type);
    send_(&p, sizeof(p));
}

static inline uint16_t age_(uint32_t now, uint32_t t0)
{
    const uint32_t a = now - t0;
    return (uint16_t)((a > 65000U) ? 65000U : a);
}

static void send_state_(const hp_t *g, uint32_t now)
{
    pk_state_t p;
    memset(&p, 0, sizeof(p));
    hdr_(&p.h, PK_STATE);
    p.phase = g->phase;
    p.holder = g->holder;
    p.flying = g->flying;
    p.thrower = g->thrower;
    p.loser = g->loser;
    p.round = g->round;
    p.passes = g->passes;
    p.phase_age = age_(now, g->phase_t0);
    p.flight_age = age_(now, g->flight_t0);
    send_(&p, sizeof(p));
}

/* The other POOM rebuilds what it needs to draw (the fuse stays secret). */
static void unpack_state_(hp_t *g, const pk_state_t *p, uint32_t now)
{
    g->phase = (p->phase <= (uint8_t)HP_PH_BOOM) ? p->phase : (uint8_t)HP_PH_READY;
    g->holder = p->holder ? 1U : 0U;
    g->flying = p->flying ? 1U : 0U;
    g->thrower = (p->thrower <= 1U) ? p->thrower : HP_NOBODY;
    g->loser = (p->loser <= 1U) ? p->loser : HP_NOBODY;
    g->round = p->round;
    g->passes = p->passes;
    g->phase_t0 = now - p->phase_age;
    g->flight_t0 = now - p->flight_age;
    g->fuse_ms = 0U;
}

/* ---- Screens ------------------------------------------------------------------ */

typedef enum
{
    SCR_TITLE = 0,
    SCR_PAIR,   /* looking for the other POOM */
    SCR_HOST,   /* runs the game (player 0) */
    SCR_GUEST,  /* shows the other POOM's game (player 1) */
    SCR_NOTE,   /* a short message, then the title */
} screen_t;

static hp_t s_g;
static screen_t s_scr = SCR_TITLE;
static bool s_two;
static uint32_t s_peer_seen;
static uint16_t s_peer_presses;
static uint16_t s_peer_seen_presses;
static bool s_peer_input_ok;
static const char *s_note1;
static const char *s_note2;
static uint32_t s_note_until;

static void draw_message_now_(const char *head, const char *l1, const char *l2)
{
    hp_draw_begin(poom_arduboy_get_buffer());
    hp_draw_message(now_ms_(), head, l1, l2);
    poom_arduboy_display();
}

static void exit_to_menu_(void)
{
    if (s_two)
    {
        for (int i = 0; i < 3; ++i)
        {
            send_simple_(PK_BYE);
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    leds_off_now_();
    draw_message_now_("HOT POTATO", "BACK TO THE", "POOM MENU");
    wifi_stop_();
    vTaskDelay(pdMS_TO_TICKS(300));
    /* The POOM bootloader already armed ota_0 for this boot, so a restart
     * lands in the main firmware. */
    esp_restart();
}

static void note_(const char *l1, const char *l2, uint32_t now)
{
    s_note1 = l1;
    s_note2 = l2;
    s_note_until = now + 1800U;
    s_scr = SCR_NOTE;
    s_two = false;
}

static void start_host_(uint32_t now)
{
    s_two = true;
    hp_new_round(&s_g, now, (uint8_t)(esp_random() & 1U));
    s_peer_seen = now;
    s_peer_input_ok = false;
    taps_clear_();
    s_scr = SCR_HOST;
}

/* Sounds and lights follow what is on screen, the same way on both POOMs. */
typedef struct
{
    uint8_t phase;
    uint8_t round;
    uint8_t passes;
    uint8_t flying;
    int count; /* 3, 2, 1 on the round start screen */
} watch_t;

static watch_t s_w;

static void react_(const hp_t *g, uint8_t me, uint32_t now)
{
    const bool new_round = (g->round != s_w.round);
    int count = 0;
    if (g->phase == (uint8_t)HP_PH_READY)
    {
        count = 3 - (int)((now - g->phase_t0) / (HP_READY_MS / 3U));
        if (count < 1)
        {
            count = 1;
        }
        if (new_round || (count != s_w.count))
        {
            play_(SFX_TICK);
        }
    }
    else if (g->phase == (uint8_t)HP_PH_PLAY)
    {
        if ((s_w.phase == (uint8_t)HP_PH_READY) && !new_round)
        {
            play_(SFX_GO);
        }
        if (!new_round && (g->passes != s_w.passes) && (g->thrower == me))
        {
            play_(SFX_THROW);
        }
        if (!new_round && s_w.flying && !g->flying && (g->holder == me))
        {
            play_(SFX_CATCH);
        }
    }
    else if ((g->phase == (uint8_t)HP_PH_BOOM) && ((s_w.phase != (uint8_t)HP_PH_BOOM) || new_round))
    {
        play_((g->loser == me) ? SFX_BOOM : SFX_WIN);
    }

    if (g->phase == (uint8_t)HP_PH_BOOM)
    {
        if (g->loser == me)
        {
            leds_set_(LED_BLAST, g->phase_t0);
        }
        else
        {
            leds_set_(LED_WIN, g->phase_t0 + HP_UHOH_MS);
        }
    }
    else
    {
        leds_set_(LED_OFF, now);
    }

    s_w.phase = g->phase;
    s_w.round = g->round;
    s_w.passes = g->passes;
    s_w.flying = g->flying;
    s_w.count = count;
}

static void react_reset_(void)
{
    memset(&s_w, 0, sizeof(s_w));
    s_w.round = 0xFFU;
    s_w.phase = 0xFFU;
    leds_set_(LED_OFF, now_ms_());
}

/* Handles what came in over the air. */
static void net_poll_(uint32_t now)
{
    if (!s_wifi_up)
    {
        return;
    }
    rx_evt_t e;
    while (xQueueReceive(s_rx_q, &e, 0) == pdTRUE)
    {
        if (memcmp(e.src, s_my_mac, 6) == 0)
        {
            continue;
        }
        const pk_hdr_t *h = (const pk_hdr_t *)e.data;
        const bool from_peer = (memcmp(e.src, s_peer, 6) == 0);
        const bool i_am_lower = (memcmp(s_my_mac, e.src, 6) < 0);

        if (s_scr == SCR_PAIR)
        {
            if ((h->type == PK_HELLO) && i_am_lower)
            {
                memcpy(s_peer, e.src, 6);
                react_reset_();
                start_host_(now);
            }
            else if ((h->type == PK_HELLO) && !i_am_lower)
            {
                memcpy(s_peer, e.src, 6); /* wait for its game to start */
            }
            else if ((h->type == PK_STATE) && !i_am_lower && (e.len == sizeof(pk_state_t)))
            {
                memcpy(s_peer, e.src, 6);
                s_two = true;
                memset(&s_g, 0, sizeof(s_g));
                unpack_state_(&s_g, (const pk_state_t *)e.data, now);
                s_peer_seen = now;
                react_reset_();
                taps_clear_();
                s_scr = SCR_GUEST;
            }
            continue;
        }

        if (!from_peer || !s_two)
        {
            continue;
        }
        s_peer_seen = now;
        if (h->type == PK_BYE)
        {
            note_("THE OTHER POOM LEFT", NULL, now);
            return;
        }
        if (s_scr == SCR_HOST)
        {
            if ((h->type == PK_INPUT) && (e.len == sizeof(pk_input_t)))
            {
                const pk_input_t *in = (const pk_input_t *)e.data;
                s_peer_presses = in->presses;
                if (!s_peer_input_ok)
                {
                    /* first report: presses before now do not count */
                    s_peer_seen_presses = in->presses;
                    s_peer_input_ok = true;
                }
            }
            else if (h->type == PK_HELLO)
            {
                react_reset_();
                start_host_(now); /* it came back to pairing: start again */
            }
        }
        else if ((s_scr == SCR_GUEST) && (h->type == PK_STATE) && (e.len == sizeof(pk_state_t)))
        {
            unpack_state_(&s_g, (const pk_state_t *)e.data, now);
        }
    }
}

static void back_to_title_(void)
{
    if (s_two)
    {
        send_simple_(PK_BYE);
        s_two = false;
    }
    leds_set_(LED_OFF, now_ms_());
    s_scr = SCR_TITLE;
    taps_clear_();
}

/* ---- Main loop -------------------------------------------------------------------- */

void app_main(void)
{
    buttons_init_();
    poom_arduboy_begin();

    /* The screen can take 400 kHz; hold DOWN while starting to keep 100 kHz. */
    vTaskDelay(pdMS_TO_TICKS(20));
    if (!held_(BTN_DOWN))
    {
        (void)i2c_set_device_speed((uint8_t)OLED_I2C_ADDRESS_DEFAULT, OLED_FAST_HZ);
    }

    esp_err_t err = nvs_flash_init();
    (void)err; /* Wi-Fi runs without saved settings, so this may fail safely */
    sound_init_();
    leds_init_();

    uint32_t b_down_since = 0U;
    bool b_was = false;
    bool b_long = false;
    uint32_t last_hello = 0U;
    taps_clear_();

    for (;;)
    {
        const uint32_t frame_start = now_ms_();
        const uint32_t now = frame_start;

        /* B: a short press goes back, holding it 1 s leaves the game. */
        bool b_short = false;
        const bool b_now = held_(BTN_B);
        if (b_now && !b_was)
        {
            b_down_since = now;
            b_long = false;
        }
        if (b_now && !b_long && ((now - b_down_since) >= EXIT_HOLD_MS))
        {
            b_long = true;
            exit_to_menu_();
        }
        if (!b_now && b_was && !b_long)
        {
            b_short = true;
        }
        b_was = b_now;
        (void)taps_(BTN_B);

        net_poll_(now);
        hp_draw_begin(poom_arduboy_get_buffer());

        switch (s_scr)
        {
        case SCR_TITLE:
            if (taps_(BTN_A))
            {
                draw_message_now_("HOT POTATO", "STARTING WI-FI", NULL);
                const esp_err_t werr = wifi_start_();
                if (werr != ESP_OK)
                {
                    note_("WI-FI DID NOT START", esp_err_to_name(werr), now_ms_());
                }
                else
                {
                    memset(s_peer, 0, sizeof(s_peer));
                    s_scr = SCR_PAIR;
                    last_hello = 0U;
                }
                hp_draw_begin(poom_arduboy_get_buffer());
            }
            else if (b_short)
            {
                exit_to_menu_();
            }
            if (s_scr == SCR_TITLE)
            {
                hp_draw_title(now);
            }
            break;

        case SCR_PAIR:
            if ((now - last_hello) >= HELLO_EVERY_MS)
            {
                last_hello = now;
                send_simple_(PK_HELLO);
            }
            (void)taps_(BTN_A);
            if (b_short)
            {
                s_scr = SCR_TITLE;
            }
            else
            {
                hp_draw_message(now, "2 POOMS", "LOOKING FOR THE", "OTHER POOM...");
                poom_arduboy_draw_tiny_text(
                    (int16_t)((HP_SW - poom_arduboy_tiny_text_width("START HOT POTATO ON IT TOO")) / 2),
                    56, "START HOT POTATO ON IT TOO", WHITE);
            }
            break;

        case SCR_HOST:
        {
            if (b_short)
            {
                back_to_title_();
                break;
            }
            if ((now - s_peer_seen) >= LINK_TIMEOUT_MS)
            {
                note_("LOST THE OTHER POOM", NULL, now);
                break;
            }
            const bool mine = taps_(BTN_A) > 0U;
            const bool theirs = s_peer_input_ok && (s_peer_presses != s_peer_seen_presses);
            s_peer_seen_presses = s_peer_presses;
            hp_step(&s_g, now);
            if (hp_can_restart(&s_g, now))
            {
                if (mine || theirs)
                {
                    hp_new_round(&s_g, now, s_g.loser); /* the loser starts with it */
                }
            }
            else
            {
                if (mine)
                {
                    (void)hp_press(&s_g, 0U, now);
                }
                if (theirs)
                {
                    (void)hp_press(&s_g, 1U, now);
                }
            }
            send_state_(&s_g, now);
            react_(&s_g, 0U, now);
            hp_draw_game(&s_g, 0U, now);
            break;
        }

        case SCR_GUEST:
        {
            pk_input_t in;
            memset(&in, 0, sizeof(in));
            hdr_(&in.h, PK_INPUT);
            in.presses = s_press[BTN_A];
            send_(&in, sizeof(in));
            (void)taps_(BTN_A);
            if (b_short)
            {
                back_to_title_();
                break;
            }
            if ((now - s_peer_seen) >= LINK_TIMEOUT_MS)
            {
                note_("LOST THE OTHER POOM", NULL, now);
                break;
            }
            react_(&s_g, 1U, now);
            hp_draw_game(&s_g, 1U, now);
            break;
        }

        case SCR_NOTE:
        default:
            (void)taps_(BTN_A);
            leds_set_(LED_OFF, now);
            hp_draw_message(now, "HOT POTATO", s_note1, s_note2);
            if ((int32_t)(now - s_note_until) >= 0)
            {
                s_scr = SCR_TITLE;
                taps_clear_();
            }
            break;
        }

        poom_arduboy_display();

        const uint32_t used = now_ms_() - frame_start;
        vTaskDelay(pdMS_TO_TICKS((used < FRAME_MS) ? (FRAME_MS - used) : 1U));
    }
}
