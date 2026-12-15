// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_poom_link.c
 * @brief POOM LINK: two POOMs find each other over ESP-NOW and swap preset messages.
 *
 * Proof of concept for POOM-to-POOM radio links. Every POOM running the app
 * broadcasts a HELLO frame on a fixed channel. A HELLO carries a sequence
 * number (so the receiver can count lost frames) and the signal strength at
 * which the sender hears the POOM it is showing (so both sides see the link in
 * both directions). Preset text messages go out as MSG frames addressed to one
 * POOM and are resent until that POOM answers with an ACK.
 *
 * All frames are broadcast, so no ESP-NOW peer list is kept beyond the
 * broadcast peer that poom_espnow adds. Frames are not encrypted: anyone near
 * can read them, so only short presets are sent.
 */

#include "menu_poom_link.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Arduboy2.h"
#include "bsp_pong.h"
#include "button_driver.h"
#include "buzzer.h"
#include "esp_err.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "input_events.h"
#include "poom_espnow.h"
#include "poom_sbus.h"
#include "poom_wifi_ctrl.h"

#define POOM_MENU_RESUME_TOPIC "poom/menu/resume"

#ifndef BUTTON_SINGLE_CLICK
#define BUTTON_SINGLE_CLICK (4U)
#endif

#define LINK_TASK_STACK (4096U)
#define LINK_TASK_PRIO (4U)
#define LINK_BUTTON_QUEUE_DEPTH (6U)
#define LINK_LOOP_MS (40U)
#define LINK_DRAW_MS (150U)
#define LINK_STATUS_HOLD_MS (1500U)

#define LINK_CHANNEL (6U)
#define LINK_HELLO_MS (250U)
#define LINK_HELLO_JITTER_MS (60U)
#define LINK_LOST_MS (2000U)
#define LINK_MSG_RETRY_MS (250U)
#define LINK_MSG_TRIES (6U)

#define LINK_MAX_PEERS (4U)
#define LINK_MAX_PENDING_ACKS (4U)
#define LINK_TEXT_MAX (24U)
#define LINK_VERSION (1U)

#define LINK_RSSI_MIN (-95)
#define LINK_RSSI_MAX (-35)
#define LINK_BAR_W (78)

typedef enum
{
    LINK_PKT_HELLO = 1,
    LINK_PKT_MSG = 2,
    LINK_PKT_ACK = 3,
} link_pkt_type_t;

/* Over-the-air frame. Little-endian, packed, sent whole (43 bytes). */
typedef struct __attribute__((packed))
{
    uint8_t magic[4];          /* "PLNK" */
    uint8_t version;           /* LINK_VERSION */
    uint8_t type;              /* link_pkt_type_t */
    uint16_t seq;              /* HELLO: sequence number. MSG/ACK: message id */
    uint8_t dst[6];            /* MSG/ACK: who it is for. HELLO: ff:ff:ff:ff:ff:ff */
    uint8_t about[6];          /* HELLO: POOM whose signal strength follows */
    int8_t about_rssi;         /* HELLO: dBm at which the sender hears @about, 0 = none */
    uint8_t text_len;          /* MSG: bytes used in text */
    char text[LINK_TEXT_MAX];  /* MSG: preset text, not NUL-terminated */
} link_pkt_t;

typedef struct
{
    bool used;
    uint8_t mac[6];
    uint32_t last_ms;
    float rssi;            /* smoothed dBm of frames from this POOM */
    int8_t they_hear_me;   /* dBm this POOM reports for us, 0 = unknown */
    bool have_seq;
    uint16_t last_seq;
    uint32_t hist;         /* one bit per HELLO slot, 1 = received, bit 0 newest */
    uint8_t hist_len;      /* valid bits in hist, up to 32 */
    bool have_msg_id;
    uint16_t last_msg_id;
} link_peer_t;

typedef struct
{
    uint8_t mac[6];
    uint16_t id;
} link_ack_t;

typedef enum
{
    LINK_OUT_IDLE = 0,
    LINK_OUT_SENDING,
    LINK_OUT_DELIVERED,
    LINK_OUT_NO_REPLY,
} link_out_state_t;

typedef struct
{
    uint8_t button;
    uint8_t event;
    uint32_t ts_ms;
} link_button_msg_t;

static const char *const s_presets[] = {
    "HELLO!",
    "PING",
    "COME HERE",
    "ON MY WAY",
    "ALL GOOD?",
    "YES",
    "NO",
    "HELP!",
};
#define LINK_PRESET_COUNT ((uint8_t)(sizeof(s_presets) / sizeof(s_presets[0])))

static const uint8_t s_magic[4] = {'P', 'L', 'N', 'K'};
static const uint8_t s_bcast[6] = {0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU};

/* Shared between the ESP-NOW RX task and the app task; guarded by s_lock. */
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_active = false;
static uint8_t s_my_mac[6];
static link_peer_t s_peers[LINK_MAX_PEERS];
static int8_t s_selected = -1;
static bool s_new_peer = false;
static char s_in_text[LINK_TEXT_MAX + 1U];
static uint8_t s_in_from[6];
static uint32_t s_in_ms = 0U;
static bool s_in_new = false;
static link_ack_t s_acks[LINK_MAX_PENDING_ACKS];
static uint8_t s_ack_count = 0U;
static bool s_ack_seen = false;
static uint16_t s_ack_seen_id = 0U;
static uint8_t s_ack_seen_from[6];

static uint32_t link_now_ms_(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static void link_mac_tag_(const uint8_t mac[6], char out[7])
{
    (void)snprintf(out, 7, "%02X%02X%02X", mac[3], mac[4], mac[5]);
}

static uint8_t link_popcount_(uint32_t v)
{
    uint8_t n = 0U;
    while (v != 0U)
    {
        v &= (v - 1U);
        ++n;
    }
    return n;
}

/* Must be called with s_lock held. Returns the peer slot for @mac, adding it if needed. */
static link_peer_t *link_peer_get_locked_(const uint8_t mac[6], uint32_t now)
{
    int free_slot = -1;
    int oldest = -1;
    for (int i = 0; i < (int)LINK_MAX_PEERS; ++i)
    {
        if (s_peers[i].used)
        {
            if (memcmp(s_peers[i].mac, mac, 6U) == 0)
            {
                return &s_peers[i];
            }
            if ((i != s_selected) && ((oldest < 0) || (s_peers[i].last_ms < s_peers[oldest].last_ms)))
            {
                oldest = i;
            }
        }
        else if (free_slot < 0)
        {
            free_slot = i;
        }
    }

    const int slot = (free_slot >= 0) ? free_slot : oldest;
    if (slot < 0)
    {
        return NULL;
    }

    memset(&s_peers[slot], 0, sizeof(s_peers[slot]));
    s_peers[slot].used = true;
    memcpy(s_peers[slot].mac, mac, 6U);
    s_peers[slot].last_ms = now;
    if (s_selected < 0)
    {
        s_selected = (int8_t)slot;
        s_new_peer = true;
    }
    return &s_peers[slot];
}

/* Must be called with s_lock held. Records one HELLO sequence number for loss counting. */
static void link_peer_note_seq_locked_(link_peer_t *p, uint16_t seq)
{
    if (!p->have_seq)
    {
        p->have_seq = true;
        p->last_seq = seq;
        p->hist = 1U;
        p->hist_len = 1U;
        return;
    }

    const uint16_t gap = (uint16_t)(seq - p->last_seq);
    if (gap == 0U)
    {
        return; /* duplicate */
    }
    if (gap > 64U)
    {
        /* The other POOM restarted the app or the count wrapped oddly: start again. */
        p->last_seq = seq;
        p->hist = 1U;
        p->hist_len = 1U;
        return;
    }

    p->last_seq = seq;
    p->hist = (gap >= 32U) ? 0U : (p->hist << gap);
    p->hist |= 1U;
    const uint16_t len = (uint16_t)p->hist_len + gap;
    p->hist_len = (uint8_t)((len > 32U) ? 32U : len);
}

static void link_rx_cb_(const poom_espnow_rx_frame_t *frame, void *user_ctx)
{
    (void)user_ctx;
    if ((frame == NULL) || !s_active || (frame->len < offsetof(link_pkt_t, text)))
    {
        return;
    }

    link_pkt_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    memcpy(&pkt, frame->data, (frame->len < sizeof(pkt)) ? frame->len : sizeof(pkt));
    if ((memcmp(pkt.magic, s_magic, sizeof(s_magic)) != 0) || (pkt.version != LINK_VERSION))
    {
        return;
    }
    if (memcmp(frame->src_mac, s_my_mac, 6U) == 0)
    {
        return;
    }

    const bool for_me = (memcmp(pkt.dst, s_my_mac, 6U) == 0) || (memcmp(pkt.dst, s_bcast, 6U) == 0);
    const uint32_t now = link_now_ms_();

    portENTER_CRITICAL(&s_lock);
    link_peer_t *p = link_peer_get_locked_(frame->src_mac, now);
    if (p != NULL)
    {
        p->last_ms = now;
        if (frame->rssi_dbm != 0)
        {
            p->rssi = (p->rssi == 0.0f) ? (float)frame->rssi_dbm
                                        : (0.7f * p->rssi) + (0.3f * (float)frame->rssi_dbm);
        }

        if (pkt.type == LINK_PKT_HELLO)
        {
            link_peer_note_seq_locked_(p, pkt.seq);
            /* 0 when that POOM is showing another POOM or hears nobody yet. */
            p->they_hear_me = (memcmp(pkt.about, s_my_mac, 6U) == 0) ? pkt.about_rssi : 0;
        }
        else if ((pkt.type == LINK_PKT_MSG) && for_me)
        {
            /* Answer every copy (our ACK may have been lost), show each message once. */
            if (s_ack_count < LINK_MAX_PENDING_ACKS)
            {
                memcpy(s_acks[s_ack_count].mac, frame->src_mac, 6U);
                s_acks[s_ack_count].id = pkt.seq;
                ++s_ack_count;
            }
            if (!p->have_msg_id || (p->last_msg_id != pkt.seq))
            {
                p->have_msg_id = true;
                p->last_msg_id = pkt.seq;
                const uint8_t n = (pkt.text_len > LINK_TEXT_MAX) ? LINK_TEXT_MAX : pkt.text_len;
                for (uint8_t i = 0U; i < n; ++i)
                {
                    const char c = pkt.text[i];
                    s_in_text[i] = ((c >= ' ') && (c <= '~')) ? c : '?';
                }
                s_in_text[n] = '\0';
                memcpy(s_in_from, frame->src_mac, 6U);
                s_in_ms = now;
                s_in_new = true;
            }
        }
        else if ((pkt.type == LINK_PKT_ACK) && for_me)
        {
            s_ack_seen = true;
            s_ack_seen_id = pkt.seq;
            memcpy(s_ack_seen_from, frame->src_mac, 6U);
        }
    }
    portEXIT_CRITICAL(&s_lock);
}

static void link_pkt_init_(link_pkt_t *pkt, link_pkt_type_t type, uint16_t seq, const uint8_t dst[6])
{
    memset(pkt, 0, sizeof(*pkt));
    memcpy(pkt->magic, s_magic, sizeof(s_magic));
    pkt->version = LINK_VERSION;
    pkt->type = (uint8_t)type;
    pkt->seq = seq;
    memcpy(pkt->dst, dst, 6U);
}

static void link_send_hello_(uint16_t seq)
{
    link_pkt_t pkt;
    link_pkt_init_(&pkt, LINK_PKT_HELLO, seq, s_bcast);

    portENTER_CRITICAL(&s_lock);
    if ((s_selected >= 0) && s_peers[s_selected].used &&
        ((link_now_ms_() - s_peers[s_selected].last_ms) < LINK_LOST_MS))
    {
        memcpy(pkt.about, s_peers[s_selected].mac, 6U);
        float r = s_peers[s_selected].rssi;
        if (r > -1.0f)
        {
            r = -1.0f;
        }
        if (r < -127.0f)
        {
            r = -127.0f;
        }
        pkt.about_rssi = (int8_t)(r - 0.5f);
    }
    portEXIT_CRITICAL(&s_lock);

    (void)poom_espnow_send(s_bcast, &pkt, sizeof(pkt));
}

static void link_send_msg_(uint16_t id, const uint8_t dst[6], const char *text)
{
    link_pkt_t pkt;
    link_pkt_init_(&pkt, LINK_PKT_MSG, id, dst);
    const size_t n = strnlen(text, LINK_TEXT_MAX);
    memcpy(pkt.text, text, n);
    pkt.text_len = (uint8_t)n;
    (void)poom_espnow_send(s_bcast, &pkt, sizeof(pkt));
}

static void link_send_pending_acks_(void)
{
    link_ack_t acks[LINK_MAX_PENDING_ACKS];
    uint8_t count;

    portENTER_CRITICAL(&s_lock);
    count = s_ack_count;
    memcpy(acks, s_acks, sizeof(acks));
    s_ack_count = 0U;
    portEXIT_CRITICAL(&s_lock);

    for (uint8_t i = 0U; i < count; ++i)
    {
        link_pkt_t pkt;
        link_pkt_init_(&pkt, LINK_PKT_ACK, acks[i].id, acks[i].mac);
        (void)poom_espnow_send(s_bcast, &pkt, sizeof(pkt));
    }
}

static void link_beep_(uint32_t hz, uint32_t ms)
{
#if defined(PIN_NUM_BUZZER)
    buzzer_tone(hz, ms);
#else
    (void)hz;
    vTaskDelay(pdMS_TO_TICKS(ms));
#endif
}

/* ---- Drawing ---------------------------------------------------------- */

typedef struct
{
    bool have_peer;
    bool alive;
    uint8_t mac[6];
    uint32_t age_ms;
    float rssi;
    int8_t they_hear_me;
    uint8_t hist_len;
    uint32_t hist;
    uint8_t peer_count;
    uint8_t peer_pos;
    char in_text[LINK_TEXT_MAX + 1U];
    uint32_t in_ms;
} link_view_t;

static void link_take_view_(link_view_t *v, uint32_t now)
{
    memset(v, 0, sizeof(*v));
    portENTER_CRITICAL(&s_lock);
    for (uint8_t i = 0U; i < LINK_MAX_PEERS; ++i)
    {
        if (s_peers[i].used)
        {
            if ((int8_t)i == s_selected)
            {
                v->peer_pos = v->peer_count;
            }
            ++v->peer_count;
        }
    }
    if ((s_selected >= 0) && s_peers[s_selected].used)
    {
        const link_peer_t *p = &s_peers[s_selected];
        v->have_peer = true;
        memcpy(v->mac, p->mac, 6U);
        v->age_ms = now - p->last_ms;
        v->alive = v->age_ms < LINK_LOST_MS;
        v->rssi = p->rssi;
        v->they_hear_me = p->they_hear_me;
        v->hist = p->hist;
        v->hist_len = p->hist_len;
    }
    memcpy(v->in_text, s_in_text, sizeof(v->in_text));
    v->in_ms = s_in_ms;
    portEXIT_CRITICAL(&s_lock);
}

static void link_text_(int16_t x, int16_t y, const char *text)
{
    poom_arduboy_set_cursor(x, y);
    (void)poom_arduboy_print(text);
}

static void link_draw_(uint8_t preset,
                       uint8_t out_preset,
                       link_out_state_t out_state,
                       uint32_t out_ms,
                       uint32_t now)
{
    link_view_t v;
    char line[40];
    char tag[7];

    link_take_view_(&v, now);

    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);

    /* Header: name, POOM count when more than one, channel. */
    link_text_(2, 2, "POOM LINK");
    if (v.peer_count > 1U)
    {
        (void)snprintf(line, sizeof(line), "%u/%u", (unsigned)(v.peer_pos + 1U), (unsigned)v.peer_count);
        link_text_(68, 2, line);
    }
    (void)snprintf(line, sizeof(line), "CH%u", (unsigned)LINK_CHANNEL);
    link_text_(104, 2, line);
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 11, INVERT);

    /* Who we are linked to and how well we hear them. */
    if (!v.have_peer)
    {
        link_mac_tag_(s_my_mac, tag);
        (void)snprintf(line, sizeof(line), "SEARCHING  ME %s", tag);
        link_text_(0, 14, line);
    }
    else
    {
        link_mac_tag_(v.mac, tag);
        if (v.alive)
        {
            (void)snprintf(line, sizeof(line), "PEER %s %ddBm", tag, (int)(v.rssi - 0.5f));
        }
        else
        {
            uint32_t secs = v.age_ms / 1000U;
            if (secs > 999U)
            {
                secs = 999U;
            }
            (void)snprintf(line, sizeof(line), "PEER %s LOST %lus", tag, (unsigned long)secs);
        }
        link_text_(0, 14, line);
    }

    /* Signal bar and HELLO loss over the last 32 slots (about 8 seconds). */
    poom_arduboy_draw_rect(0, 24, LINK_BAR_W, 7, WHITE);
    if (v.have_peer && v.alive)
    {
        int32_t r = (int32_t)v.rssi;
        if (r < LINK_RSSI_MIN)
        {
            r = LINK_RSSI_MIN;
        }
        if (r > LINK_RSSI_MAX)
        {
            r = LINK_RSSI_MAX;
        }
        const int16_t fill = (int16_t)(((r - LINK_RSSI_MIN) * (LINK_BAR_W - 2)) / (LINK_RSSI_MAX - LINK_RSSI_MIN));
        if (fill > 0)
        {
            poom_arduboy_fill_rect(1, 25, fill, 5, WHITE);
        }
    }
    if (v.have_peer && v.alive && (v.hist_len >= 4U))
    {
        const uint32_t mask = (v.hist_len >= 32U) ? 0xffffffffU : ((1U << v.hist_len) - 1U);
        const uint8_t got = link_popcount_(v.hist & mask);
        const unsigned loss = (unsigned)(((uint32_t)(v.hist_len - got) * 100U) / v.hist_len);
        (void)snprintf(line, sizeof(line), "LOSS%3u%%", loss);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "LOSS  --");
    }
    link_text_(80, 24, line);

    /* How well the other POOM hears us (from its HELLO frames). */
    if (v.have_peer && v.alive && (v.they_hear_me != 0))
    {
        (void)snprintf(line, sizeof(line), "THEY HEAR ME %ddBm", (int)v.they_hear_me);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "THEY HEAR ME --");
    }
    link_text_(0, 34, line);

    /* Latest message, in or out. */
    const bool show_out = (out_state != LINK_OUT_IDLE) && ((v.in_ms == 0U) || ((int32_t)(out_ms - v.in_ms) >= 0));
    if (show_out)
    {
        const char *state = (out_state == LINK_OUT_SENDING)     ? "..."
                            : (out_state == LINK_OUT_DELIVERED) ? "OK"
                                                                : "FAIL";
        (void)snprintf(line, sizeof(line), "OUT %s %s", s_presets[out_preset], state);
    }
    else if (v.in_ms != 0U)
    {
        (void)snprintf(line, sizeof(line), "IN  %s", v.in_text);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "NO MESSAGES YET");
    }
    link_text_(0, 44, line);

    /* Preset picker. */
    (void)snprintf(line, sizeof(line), "<%s>", s_presets[preset]);
    link_text_(0, 56, line);
    link_text_(92, 56, "A:SEND");

    poom_arduboy_display();
}

static void link_draw_status_(const char *l1, const char *l2)
{
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    link_text_(2, 2, "POOM LINK");
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 11, INVERT);
    link_text_(4, 22, (l1 != NULL) ? l1 : "");
    link_text_(4, 34, (l2 != NULL) ? l2 : "");
    poom_arduboy_display();
}

/* ---- App task --------------------------------------------------------- */

static void link_button_cb_(const poom_sbus_msg_t *msg, void *user_ctx)
{
    link_button_msg_t button_msg;
    QueueHandle_t q = (QueueHandle_t)user_ctx;

    if ((msg == NULL) || (msg->len < sizeof(button_event_msg_t)) || (q == NULL))
    {
        return;
    }
    (void)memcpy(&button_msg, msg->data, sizeof(button_msg));
    (void)xQueueSend(q, &button_msg, 0);
}

static void link_select_step_(int dir)
{
    portENTER_CRITICAL(&s_lock);
    if (s_selected >= 0)
    {
        for (int step = 1; step <= (int)LINK_MAX_PEERS; ++step)
        {
            const int i = (s_selected + (dir * step) + (int)LINK_MAX_PEERS * 2) % (int)LINK_MAX_PEERS;
            if (s_peers[i].used)
            {
                s_selected = (int8_t)i;
                break;
            }
        }
    }
    portEXIT_CRITICAL(&s_lock);
}

static void link_reset_state_(void)
{
    portENTER_CRITICAL(&s_lock);
    memset(s_peers, 0, sizeof(s_peers));
    s_selected = -1;
    s_new_peer = false;
    memset(s_in_text, 0, sizeof(s_in_text));
    s_in_ms = 0U;
    s_in_new = false;
    s_ack_count = 0U;
    s_ack_seen = false;
    portEXIT_CRITICAL(&s_lock);
}

static void link_finish_(QueueHandle_t q, bool espnow_started)
{
    s_active = false;
    if (espnow_started)
    {
        (void)poom_espnow_stop();
    }
    (void)poom_sbus_unsubscribe_cb("input/button", link_button_cb_, q);
    if (q != NULL)
    {
        vQueueDelete(q);
    }
    const uint8_t token = 1U;
    (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    vTaskDelete(NULL);
}

static void link_task_(void *arg)
{
    (void)arg;

    QueueHandle_t q = xQueueCreate(LINK_BUTTON_QUEUE_DEPTH, sizeof(link_button_msg_t));
    if (q == NULL)
    {
        link_draw_status_("NO MEMORY", "Try again");
        vTaskDelay(pdMS_TO_TICKS(LINK_STATUS_HOLD_MS));
        link_finish_(NULL, false);
        return;
    }
    if (!poom_sbus_subscribe_cb("input/button", link_button_cb_, q))
    {
        link_draw_status_("NO INPUT", "Try again");
        vTaskDelay(pdMS_TO_TICKS(LINK_STATUS_HOLD_MS));
        link_finish_(q, false);
        return;
    }

    link_draw_status_("Starting radio...", NULL);
    link_reset_state_();

#if defined(PIN_NUM_BUZZER)
    buzzer_init(PIN_NUM_BUZZER);
#endif

    /* Start from a clean driver: a previous app may have left Wi-Fi in another mode. */
    (void)poom_wifi_ctrl_deinit();

    poom_espnow_config_t cfg;
    poom_espnow_config_default(&cfg);
    cfg.channel = LINK_CHANNEL;
    cfg.add_broadcast_peer = true;
    poom_espnow_register_rx_cb(link_rx_cb_, NULL);
    esp_err_t err = poom_espnow_start(&cfg);
    if (err == ESP_OK)
    {
        err = esp_wifi_get_mac(WIFI_IF_STA, s_my_mac);
    }
    if (err != ESP_OK)
    {
        link_draw_status_("ESP-NOW FAILED", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(LINK_STATUS_HOLD_MS * 2U));
        if (poom_espnow_is_running())
        {
            link_finish_(q, true);
        }
        else
        {
            (void)poom_wifi_ctrl_deinit();
            link_finish_(q, false);
        }
        return;
    }
    s_active = true;

    uint8_t preset = 0U;
    uint16_t hello_seq = (uint16_t)esp_random();
    uint16_t msg_id = (uint16_t)esp_random();
    uint32_t now = link_now_ms_();
    uint32_t next_hello = now;
    uint32_t next_draw = now;

    link_out_state_t out_state = LINK_OUT_IDLE;
    uint8_t out_preset = 0U;
    uint8_t out_dst[6];
    uint8_t out_tries = 0U;
    uint32_t out_ms = 0U;
    uint32_t out_next_try = 0U;

    bool was_alive = false;
    uint8_t was_mac[6] = {0};
    bool quit = false;

    (void)xQueueReset(q);

    while (!quit)
    {
        link_button_msg_t b;
        bool redraw = false;
        if (xQueueReceive(q, &b, pdMS_TO_TICKS(LINK_LOOP_MS)) == pdPASS)
        {
            if (b.event == BUTTON_SINGLE_CLICK)
            {
                switch (b.button)
                {
                case BUTTON_B:
                    quit = true;
                    break;
                case BUTTON_LEFT:
                    preset = (uint8_t)((preset + LINK_PRESET_COUNT - 1U) % LINK_PRESET_COUNT);
                    break;
                case BUTTON_RIGHT:
                    preset = (uint8_t)((preset + 1U) % LINK_PRESET_COUNT);
                    break;
                case BUTTON_UP:
                    link_select_step_(-1);
                    break;
                case BUTTON_DOWN:
                    link_select_step_(1);
                    break;
                case BUTTON_A:
                {
                    bool have = false;
                    portENTER_CRITICAL(&s_lock);
                    if ((s_selected >= 0) && s_peers[s_selected].used)
                    {
                        memcpy(out_dst, s_peers[s_selected].mac, 6U);
                        have = true;
                    }
                    s_ack_seen = false;
                    portEXIT_CRITICAL(&s_lock);
                    if (!have)
                    {
                        memcpy(out_dst, s_bcast, 6U); /* nobody seen yet: anyone may answer */
                    }
                    ++msg_id;
                    out_preset = preset;
                    out_state = LINK_OUT_SENDING;
                    out_tries = 0U;
                    out_ms = link_now_ms_();
                    out_next_try = out_ms;
                    break;
                }
                default:
                    break;
                }
                redraw = true;
            }
        }
        if (quit)
        {
            break;
        }

        now = link_now_ms_();

        if ((int32_t)(now - next_hello) >= 0)
        {
            link_send_hello_(hello_seq++);
            next_hello = now + LINK_HELLO_MS - (LINK_HELLO_JITTER_MS / 2U) + (esp_random() % LINK_HELLO_JITTER_MS);
        }

        link_send_pending_acks_();

        if (out_state == LINK_OUT_SENDING)
        {
            bool acked = false;
            portENTER_CRITICAL(&s_lock);
            if (s_ack_seen && (s_ack_seen_id == msg_id) &&
                ((memcmp(out_dst, s_bcast, 6U) == 0) || (memcmp(s_ack_seen_from, out_dst, 6U) == 0)))
            {
                acked = true;
                s_ack_seen = false;
            }
            portEXIT_CRITICAL(&s_lock);

            if (acked)
            {
                out_state = LINK_OUT_DELIVERED;
                redraw = true;
                link_beep_(2600U, 40U);
            }
            else if ((int32_t)(now - out_next_try) >= 0)
            {
                if (out_tries >= LINK_MSG_TRIES)
                {
                    out_state = LINK_OUT_NO_REPLY;
                    redraw = true;
                    link_beep_(400U, 120U);
                }
                else
                {
                    link_send_msg_(msg_id, out_dst, s_presets[out_preset]);
                    ++out_tries;
                    out_next_try = now + LINK_MSG_RETRY_MS;
                }
            }
        }

        /* Sounds for a new message and for the shown POOM appearing or dropping out. */
        bool in_new;
        bool new_peer;
        bool alive = false;
        uint8_t mac[6] = {0};
        portENTER_CRITICAL(&s_lock);
        in_new = s_in_new;
        s_in_new = false;
        new_peer = s_new_peer;
        s_new_peer = false;
        if ((s_selected >= 0) && s_peers[s_selected].used)
        {
            alive = (now - s_peers[s_selected].last_ms) < LINK_LOST_MS;
            memcpy(mac, s_peers[s_selected].mac, 6U);
        }
        portEXIT_CRITICAL(&s_lock);

        if (in_new)
        {
            redraw = true;
            link_beep_(1800U, 60U);
            link_beep_(2400U, 90U);
        }
        if (memcmp(mac, was_mac, 6U) != 0)
        {
            /* Switched to another POOM: no found/lost sound for the switch itself. */
            memcpy(was_mac, mac, 6U);
            was_alive = alive;
            if (new_peer)
            {
                link_beep_(1500U, 50U);
                link_beep_(2000U, 70U);
            }
            redraw = true;
        }
        else if (alive != was_alive)
        {
            was_alive = alive;
            redraw = true;
            if (alive)
            {
                link_beep_(1500U, 50U);
                link_beep_(2000U, 70U);
            }
            else
            {
                link_beep_(600U, 160U);
            }
        }

        if (redraw || ((int32_t)(now - next_draw) >= 0))
        {
            link_draw_(preset, out_preset, out_state, out_ms, now);
            next_draw = now + LINK_DRAW_MS;
        }
    }

    link_finish_(q, true);
}

void menu_poom_link_show(void)
{
    if (xTaskCreate(link_task_, "poom_link", LINK_TASK_STACK, NULL, LINK_TASK_PRIO, NULL) != pdPASS)
    {
        link_draw_status_("Task create", "failed");
        vTaskDelay(pdMS_TO_TICKS(LINK_STATUS_HOLD_MS));
        const uint8_t token = 1U;
        (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    }
}
