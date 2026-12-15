/*
 * SPDX-License-Identifier: MIT
 *
 * TETHER for the POOM (standalone GAME SLOT image).
 *
 * Two climbers tied by a rope swing from ring to ring through the jungle.
 * SOLO: one POOM, LEFT holds the back climber's ring, A the other's.
 * 2 POOMS: each POOM is one climber and holds with A. The POOM with the lower
 * Wi-Fi address runs the game and sends what to show to the other one over
 * ESP-NOW on channel 1; the other one sends its A button back.
 *
 * Buttons on the title screen: UP / DOWN pick, A starts or changes the level,
 * B goes back to the POOM menu. In a game B goes back to the title.
 * Holding B for 1 s anywhere goes back to the POOM menu, and so does the
 * LEFT + A + B exit combo of the main firmware.
 *
 * Going back is a restart: the game lives in its own slot (ota_1) and the
 * POOM bootloader starts the main firmware (ota_0) on the next boot.
 */

#include <math.h>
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
#include "esp_mac.h"
#include "esp_now.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "heap_memory_layout.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "Arduboy2.h"
#include "bsp_pong.h"
#include "buzzer.h"
#include "i2c.h"
#include "oled_def.h"

#include "tether_draw.h"
#include "tether_game.h"

/* Keep the LP-core exit watcher of the main firmware alive: its loop sits at
 * the top of LP RAM, so keep this game's heap out of that window. */
#define POOM_LPW_WINDOW_START 0x50003E00u
#define POOM_LPW_WINDOW_END   0x50003FC0u
SOC_RESERVE_MEMORY_REGION(POOM_LPW_WINDOW_START, POOM_LPW_WINDOW_END, poom_lpw_window_tether);

#define FRAME_MS        (33U)
#define EXIT_HOLD_MS    (1000U)
#define OLED_FAST_HZ    (400000U)
#define LINK_TIMEOUT_MS (2000U)
#define HELLO_EVERY_MS  (150U)

#define NVS_NS     "tether"
#define NVS_LEVEL  "level"
#define NVS_BEST0  "best0"
#define NVS_BEST1  "best1"

uint32_t tg_rand_u32(void)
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
    const esp_timer_create_args_t targs = {.callback = btn_poll_, .name = "tether_btn"};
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
        case TG_SFX_GRAB:  buzzer_tone(1800U, 8U); break;
        case TG_SFX_KICK:  buzzer_tone(900U, 6U); break;
        case TG_SFX_HIT:   buzzer_tone(260U, 30U); break;
        case TG_SFX_TIRED: buzzer_tone(400U, 20U); break;
        case TG_SFX_FALL:  buzzer_tone(220U, 60U); break;
        case TG_SFX_START: buzzer_tone(1200U, 20U); break;
        default: break;
        }
    }
}

static void sound_init_(void)
{
    buzzer_init(PIN_NUM_BUZZER);
    s_snd_q = xQueueCreate(8, sizeof(uint8_t));
    if (s_snd_q != NULL)
    {
        (void)xTaskCreate(snd_task_, "tether_snd", 2048, NULL, 2, NULL);
    }
}

static void play_(uint8_t id)
{
    if (s_snd_q != NULL)
    {
        (void)xQueueSend(s_snd_q, &id, 0);
    }
}

/* ---- Settings -------------------------------------------------------------- */

static uint8_t s_level;
static uint32_t s_best[2];

static void load_settings_(void)
{
    nvs_handle_t h;
    uint8_t v = 0U;
    uint32_t b = 0U;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
    {
        return;
    }
    if ((nvs_get_u8(h, NVS_LEVEL, &v) == ESP_OK) && (v < 2U)) s_level = v;
    if (nvs_get_u32(h, NVS_BEST0, &b) == ESP_OK) s_best[0] = b;
    if (nvs_get_u32(h, NVS_BEST1, &b) == ESP_OK) s_best[1] = b;
    nvs_close(h);
}

static void save_settings_(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
    {
        return;
    }
    (void)nvs_set_u8(h, NVS_LEVEL, s_level);
    (void)nvs_set_u32(h, NVS_BEST0, s_best[0]);
    (void)nvs_set_u32(h, NVS_BEST1, s_best[1]);
    (void)nvs_commit(h);
    nvs_close(h);
}

/* ---- ESP-NOW link ------------------------------------------------------------ */

#define ESPNOW_CHANNEL (1)
#define PK_MAGIC (0x52485454u) /* "TTHR" */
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
    int16_t x; /* 1/8 units from the camera */
    int16_t y;
} pk_xy_t;

typedef struct __attribute__((packed))
{
    pk_hdr_t h;
    uint8_t level;
} pk_hello_t;

typedef struct __attribute__((packed))
{
    pk_hdr_t h;
    uint8_t held;      /* A held */
    uint16_t presses;  /* A presses so far */
} pk_input_t;

typedef struct __attribute__((packed))
{
    pk_hdr_t h;
    uint8_t phase;
    uint8_t level;
    uint8_t flags;     /* bit0 new best, bit1 swung */
    uint16_t meters;
    uint16_t best;
    uint8_t sfx_head;
    uint8_t sfx[4];    /* sfx_head-4 .. sfx_head-1 */
    float camx;
    float camy;
    uint16_t phase_age;
    uint16_t end_age;
    uint8_t bar_n;
    pk_xy_t bars[TG_BAR_MAX];
    struct __attribute__((packed))
    {
        pk_xy_t p;
        int8_t bar;
        uint8_t flags; /* bit0 stunned, bit1 holding button */
        uint8_t stamina;
    } c[2];
    struct __attribute__((packed))
    {
        uint8_t st;    /* bit7 wing frame */
        pk_xy_t p;     /* y includes the bob */
        uint16_t age;
    } birds[TG_BIRD_MAX];
    struct __attribute__((packed))
    {
        uint8_t st;
        pk_xy_t p;
        uint16_t age;
    } rocks[TG_ROCK_MAX];
    struct __attribute__((packed))
    {
        uint8_t on;
        pk_xy_t p;
        uint16_t age;
    } poofs[TG_POOF_MAX];
} pk_state_t;

_Static_assert(sizeof(pk_state_t) <= 250, "ESP-NOW packet too big");

typedef struct
{
    uint8_t src[6];
    uint8_t len;
    uint8_t data[250];
} rx_evt_t;

static const uint8_t s_bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static uint8_t s_my_mac[6];
static uint8_t s_peer[6];
static bool s_wifi_up;
static QueueHandle_t s_rx_q;

static void on_recv_(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if ((info == NULL) || (data == NULL) || (len < (int)sizeof(pk_hdr_t)) || (len > 250))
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
        s_rx_q = xQueueCreate(6, sizeof(rx_evt_t));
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
    pk_hello_t p = {0};
    hdr_(&p.h, type);
    p.level = s_level;
    send_(&p, sizeof(p));
}

static inline int16_t q8_(float v)
{
    float s = v * 8.0f;
    s = (s > 32000.0f) ? 32000.0f : ((s < -32000.0f) ? -32000.0f : s);
    return (int16_t)lroundf(s);
}

static void pack_xy_(pk_xy_t *o, const tg_t *g, float x, float y)
{
    o->x = q8_(x - g->camx);
    o->y = q8_(y - g->camy);
}

static void unpack_xy_(const pk_xy_t *i, const tg_t *g, float *x, float *y)
{
    *x = g->camx + ((float)i->x / 8.0f);
    *y = g->camy + ((float)i->y / 8.0f);
}

static inline uint16_t age_(uint32_t now, uint32_t t0)
{
    const uint32_t a = now - t0;
    return (uint16_t)((a > 65000U) ? 65000U : a);
}

static void pack_state_(pk_state_t *p, const tg_t *g, uint32_t now)
{
    memset(p, 0, sizeof(*p));
    hdr_(&p->h, PK_STATE);
    p->phase = (uint8_t)g->phase;
    p->level = g->level;
    p->flags = (uint8_t)((g->new_best ? 1U : 0U) | (g->swung ? 2U : 0U));
    p->meters = (uint16_t)((g->meters > 65000U) ? 65000U : g->meters);
    p->best = (uint16_t)((g->best > 65000U) ? 65000U : g->best);
    p->sfx_head = g->sfx_head;
    for (int i = 0; i < 4; ++i)
    {
        p->sfx[i] = g->sfx[(uint8_t)(g->sfx_head - 4 + i) % TG_SFX_MAX];
    }
    p->camx = g->camx;
    p->camy = g->camy;
    p->phase_age = age_(now, g->phase_ms);
    p->end_age = age_(now, g->end_ms);
    p->bar_n = g->bar_n;
    for (int i = 0; i < (int)g->bar_n; ++i)
    {
        pack_xy_(&p->bars[i], g, g->bars[i].x, g->bars[i].y);
    }
    for (int i = 0; i < 2; ++i)
    {
        const tg_climber_t *c = &g->c[i];
        pack_xy_(&p->c[i].p, g, c->x, c->y);
        p->c[i].bar = (int8_t)c->bar;
        p->c[i].flags = (uint8_t)((((int32_t)(now - c->stun_until) < 0) ? 1U : 0U) | (c->want ? 2U : 0U));
        p->c[i].stamina = (uint8_t)lroundf(c->stamina * 255.0f);
    }
    for (int i = 0; i < (int)TG_BIRD_MAX; ++i)
    {
        const tg_bird_t *b = &g->birds[i];
        const float by = b->y + (2.0f * sinf(b->phase * 0.35f));
        p->birds[i].st = (uint8_t)(b->st | ((((int)b->phase) & 1) ? 0x80U : 0U));
        pack_xy_(&p->birds[i].p, g, b->x, (b->st == 2U) ? by : b->y);
        p->birds[i].age = age_(now, b->t0);
    }
    for (int i = 0; i < (int)TG_ROCK_MAX; ++i)
    {
        const tg_rock_t *r = &g->rocks[i];
        p->rocks[i].st = r->st;
        pack_xy_(&p->rocks[i].p, g, r->x, r->y);
        p->rocks[i].age = age_(now, r->t0);
    }
    for (int i = 0; i < (int)TG_POOF_MAX; ++i)
    {
        const tg_poof_t *f = &g->poofs[i];
        p->poofs[i].on = f->on ? 1U : 0U;
        pack_xy_(&p->poofs[i].p, g, f->x, f->y);
        p->poofs[i].age = age_(now, f->t0);
    }
}

/* The guest rebuilds just what the drawing needs. */
static void unpack_state_(tg_t *g, const pk_state_t *p, uint32_t now)
{
    g->phase = (tg_phase_t)p->phase;
    g->level = p->level;
    g->new_best = (p->flags & 1U) != 0U;
    g->swung = (p->flags & 2U) != 0U;
    g->meters = p->meters;
    g->best = p->best;
    for (int i = 0; i < 4; ++i)
    {
        g->sfx[(uint8_t)(p->sfx_head - 4 + i) % TG_SFX_MAX] = p->sfx[i];
    }
    g->sfx_head = p->sfx_head;
    g->camx = p->camx;
    g->camy = p->camy;
    g->phase_ms = now - p->phase_age;
    g->end_ms = now - p->end_age;
    g->bar_n = (p->bar_n > TG_BAR_MAX) ? (uint8_t)TG_BAR_MAX : p->bar_n;
    for (int i = 0; i < (int)g->bar_n; ++i)
    {
        unpack_xy_(&p->bars[i], g, &g->bars[i].x, &g->bars[i].y);
    }
    for (int i = 0; i < 2; ++i)
    {
        tg_climber_t *c = &g->c[i];
        unpack_xy_(&p->c[i].p, g, &c->x, &c->y);
        c->bar = (int16_t)p->c[i].bar;
        if ((c->bar < TG_NO_BAR) || (c->bar >= (int)g->bar_n))
        {
            c->bar = TG_NO_BAR;
        }
        c->stun_until = (p->c[i].flags & 1U) ? (now + 100U) : (now - 1U);
        c->want = (p->c[i].flags & 2U) != 0U;
        c->stamina = (float)p->c[i].stamina / 255.0f;
    }
    for (int i = 0; i < (int)TG_BIRD_MAX; ++i)
    {
        tg_bird_t *b = &g->birds[i];
        b->st = p->birds[i].st & 0x7FU;
        b->phase = (p->birds[i].st & 0x80U) ? 1.0f : 0.0f;
        float y;
        unpack_xy_(&p->birds[i].p, g, &b->x, &y);
        b->y = (b->st == 2U) ? (y - (2.0f * sinf(b->phase * 0.35f))) : y;
        b->t0 = now - p->birds[i].age;
    }
    for (int i = 0; i < (int)TG_ROCK_MAX; ++i)
    {
        tg_rock_t *r = &g->rocks[i];
        r->st = p->rocks[i].st;
        unpack_xy_(&p->rocks[i].p, g, &r->x, &r->y);
        r->t0 = now - p->rocks[i].age;
    }
    for (int i = 0; i < (int)TG_POOF_MAX; ++i)
    {
        tg_poof_t *f = &g->poofs[i];
        f->on = p->poofs[i].on != 0U;
        unpack_xy_(&p->poofs[i].p, g, &f->x, &f->y);
        f->t0 = now - p->poofs[i].age;
    }
}

/* ---- Screens ------------------------------------------------------------------ */

typedef enum
{
    SCR_TITLE = 0,
    SCR_PLAY,   /* solo, or the POOM that runs a two-POOM game */
    SCR_PAIR,   /* looking for the other POOM */
    SCR_GUEST,  /* showing the other POOM's game */
    SCR_NOTE,   /* a short message, then the title */
} screen_t;

static tg_t s_g;
static screen_t s_scr = SCR_TITLE;
static bool s_two;
static bool s_host;
static uint32_t s_peer_seen;
static uint16_t s_peer_presses;
static uint16_t s_peer_seen_presses;
static bool s_peer_held;
static uint8_t s_sfx_seen;
static const char *s_note1;
static const char *s_note2;
static uint32_t s_note_until;
static int s_row;

static void draw_message_now_(const char *l1, const char *l2)
{
    td_message(now_ms_(), l1, l2, NULL);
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
    draw_message_now_("BACK TO THE POOM MENU", NULL);
    wifi_stop_();
    save_settings_();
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

static void start_solo_(uint32_t now)
{
    s_two = false;
    s_host = true;
    s_g.level = s_level;
    s_g.best = s_best[s_level];
    tg_new_round(&s_g, now);
    s_sfx_seen = s_g.sfx_head;
    taps_clear_();
    s_scr = SCR_PLAY;
}

static void start_host_(uint32_t now)
{
    s_two = true;
    s_host = true;
    s_g.level = s_level;
    s_g.best = s_best[s_level];
    tg_new_round(&s_g, now);
    s_sfx_seen = s_g.sfx_head;
    s_peer_seen = now;
    s_peer_seen_presses = s_peer_presses;
    taps_clear_();
    s_scr = SCR_PLAY;
}

static void end_round_(void)
{
    if (s_g.new_best && (s_g.level < 2U))
    {
        s_best[s_g.level] = s_g.best;
        save_settings_();
    }
}

static void play_sfx_(void)
{
    uint8_t n = (uint8_t)(s_g.sfx_head - s_sfx_seen);
    if (n > 4U)
    {
        s_sfx_seen = (uint8_t)(s_g.sfx_head - 4U);
    }
    while (s_sfx_seen != s_g.sfx_head)
    {
        play_(s_g.sfx[s_sfx_seen % TG_SFX_MAX]);
        s_sfx_seen++;
    }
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
                s_host = false;
                memset(&s_g, 0, sizeof(s_g));
                unpack_state_(&s_g, (const pk_state_t *)e.data, now);
                s_sfx_seen = s_g.sfx_head;
                s_peer_seen = now;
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
        if (s_host)
        {
            if ((h->type == PK_INPUT) && (e.len == sizeof(pk_input_t)))
            {
                const pk_input_t *in = (const pk_input_t *)e.data;
                s_peer_held = in->held != 0U;
                s_peer_presses = in->presses;
            }
            else if (h->type == PK_HELLO)
            {
                start_host_(now); /* it came back to pairing: start again */
            }
        }
        else if ((h->type == PK_STATE) && (e.len == sizeof(pk_state_t)))
        {
            unpack_state_(&s_g, (const pk_state_t *)e.data, now);
        }
    }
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
    (void)err; /* best scores just are not kept if this fails */
    load_settings_();
    sound_init_();

    uint32_t last = now_ms_();
    uint32_t fps_t0 = last;
    uint32_t fps_frames = 0U;
    uint32_t fps = 0U;
    uint32_t b_down_since = 0U;
    bool b_was = false;
    bool b_long = false;
    uint32_t last_hello = 0U;
    taps_clear_();

    for (;;)
    {
        const uint32_t frame_start = now_ms_();
        const uint32_t now = frame_start;
        float dt = (float)(now - last) / 1000.0f;
        last = now;
        if (dt > 0.05f) dt = 0.05f;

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

        switch (s_scr)
        {
        case SCR_TITLE:
        {
            if (taps_(BTN_UP) && (s_row > 0)) s_row--;
            if (taps_(BTN_DOWN) && (s_row < 2)) s_row++;
            const uint16_t lr = (uint16_t)(taps_(BTN_LEFT) + taps_(BTN_RIGHT));
            const uint16_t a = taps_(BTN_A);
            if ((s_row == 2) && ((lr + a) & 1U))
            {
                s_level = (uint8_t)(1U - s_level);
                save_settings_();
            }
            else if (a && (s_row == 0))
            {
                start_solo_(now);
            }
            else if (a && (s_row == 1))
            {
                draw_message_now_("STARTING WI-FI", NULL);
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
            }
            if (b_short)
            {
                exit_to_menu_();
            }
            if (s_scr == SCR_TITLE)
            {
                td_title(now, s_row, s_level, s_best[s_level]);
            }
            break;
        }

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
                td_message(now, "LOOKING FOR THE OTHER POOM", "PICK 2 POOMS ON IT TOO", "B: BACK");
            }
            break;

        case SCR_PLAY:
        {
            bool want[2];
            uint16_t taps[2];
            if (s_two)
            {
                want[0] = held_(BTN_A);
                taps[0] = taps_(BTN_A);
                want[1] = s_peer_held;
                taps[1] = (uint16_t)(s_peer_presses - s_peer_seen_presses);
                s_peer_seen_presses = s_peer_presses;
            }
            else
            {
                want[0] = held_(BTN_LEFT);
                taps[0] = taps_(BTN_LEFT);
                want[1] = held_(BTN_A);
                taps[1] = taps_(BTN_A);
            }
            if (b_short)
            {
                if (s_two)
                {
                    send_simple_(PK_BYE);
                    s_two = false;
                }
                s_scr = SCR_TITLE;
                taps_clear_();
                break;
            }
            if (s_two && ((now - s_peer_seen) >= LINK_TIMEOUT_MS))
            {
                note_("LOST THE OTHER POOM", NULL, now);
                break;
            }
            if (s_g.phase == TG_PHASE_END)
            {
                const bool again = (taps[0] > 0U) || (taps[1] > 0U);
                if (again && ((now - s_g.end_ms) >= TG_END_GUARD_MS))
                {
                    tg_new_round(&s_g, now);
                }
                else
                {
                    (void)tg_step(&s_g, now, dt, want, taps);
                }
            }
            else if (tg_step(&s_g, now, dt, want, taps))
            {
                end_round_();
            }
            play_sfx_();
            if (s_two)
            {
                static pk_state_t st;
                pack_state_(&st, &s_g, now);
                send_(&st, sizeof(st));
            }
            const td_opts_t o = {.two = s_two, .me = s_two ? 0 : -1, .fps = fps};
            td_play(&s_g, now, &o);
            if (s_g.phase == TG_PHASE_END)
            {
                td_end_box(&s_g, now, &o);
            }
            break;
        }

        case SCR_GUEST:
        {
            pk_input_t in = {0};
            hdr_(&in.h, PK_INPUT);
            in.held = held_(BTN_A) ? 1U : 0U;
            in.presses = s_press[BTN_A];
            send_(&in, sizeof(in));
            (void)taps_(BTN_A);
            if (b_short)
            {
                send_simple_(PK_BYE);
                s_two = false;
                s_scr = SCR_TITLE;
                taps_clear_();
                break;
            }
            if ((now - s_peer_seen) >= LINK_TIMEOUT_MS)
            {
                note_("LOST THE OTHER POOM", NULL, now);
                break;
            }
            play_sfx_();
            const td_opts_t o = {.two = true, .me = 1, .fps = fps};
            td_play(&s_g, now, &o);
            if (s_g.phase == TG_PHASE_END)
            {
                td_end_box(&s_g, now, &o);
            }
            break;
        }

        case SCR_NOTE:
        default:
            (void)taps_(BTN_A);
            td_message(now, s_note1, s_note2, NULL);
            if ((int32_t)(now - s_note_until) >= 0)
            {
                s_scr = SCR_TITLE;
                taps_clear_();
            }
            break;
        }

        poom_arduboy_display();

        ++fps_frames;
        if ((now - fps_t0) >= 1000U)
        {
            fps = (fps_frames * 1000U) / (now - fps_t0);
            fps_frames = 0U;
            fps_t0 = now;
        }
        const uint32_t used = now_ms_() - frame_start;
        vTaskDelay(pdMS_TO_TICKS((used < FRAME_MS) ? (FRAME_MS - used) : 1U));
    }
}
