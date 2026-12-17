// SPDX-License-Identifier: MIT
// POOM Party LAB: cooperative two-device simulation. Only synthetic messages
// are sent over the existing ESP-NOW game transport. No AP, scanning, raw
// frames, traffic forwarding, capture, or real client identifiers.

#include "menu_poom_party_lab.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "Arduboy2.h"
#include "button_driver.h"
#include "input_events.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "poom_espnow.h"
#include "poom_sbus.h"
#include "poom_wifi_ctrl.h"
#include "sd_card.h"

#ifndef BUTTON_SINGLE_CLICK
#define BUTTON_SINGLE_CLICK 4U
#endif

#define LAB_MAGIC 0x3142414CUL
#define LAB_CHANNEL 6U
#define LAB_SEND_MS 350U
#define LAB_TIMEOUT_MS 3500U
#define LAB_MAX_EVENTS 9999U
#define LAB_RESUME_TOPIC "poom/menu/resume"
#define LAB_LOG_DIR SD_CARD_PATH "/poom_party_lab"
#define LAB_LOG_PATH LAB_LOG_DIR "/events.csv"

typedef enum { LAB_SOURCE = 1, LAB_MONITOR = 2 } lab_role_t;
typedef struct
{
    uint32_t magic;
    uint32_t token;
    uint32_t echo;
    uint32_t role;
    uint32_t generated;
    uint32_t acknowledged;
} lab_packet_t;
_Static_assert(sizeof(lab_packet_t) == 24U, "lab packet layout");

typedef struct
{
    lab_packet_t packet;
    uint8_t mac[6];
} lab_rx_t;

static const uint8_t s_bcast[6] = {255,255,255,255,255,255};
static const char s_user[] = "poom_party_lab";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_running;
static bool s_rx_enabled;
static bool s_have_rx;
static lab_rx_t s_rx;
static uint32_t s_buttons;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static void line_at(int16_t y, const char *line)
{
    poom_arduboy_set_cursor(0, y);
    (void)poom_arduboy_print(line);
}

static void draw_header(void)
{
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    line_at(1, "POOM PARTY LAB");
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 10, INVERT);
}

static void status(const char *a, const char *b)
{
    draw_header();
    line_at(17, a);
    line_at(30, b);
    poom_arduboy_display();
}

static void button_cb(const poom_sbus_msg_t *msg, void *ctx)
{
    (void)ctx;
    button_event_msg_t b;
    if (!msg || msg->len < sizeof(b)) return;
    memcpy(&b, msg->data, sizeof(b));
    if (b.event != BUTTON_SINGLE_CLICK || b.button > BUTTON_DOWN) return;
    portENTER_CRITICAL(&s_lock);
    s_buttons |= 1UL << b.button;
    portEXIT_CRITICAL(&s_lock);
}

static uint32_t take_buttons(void)
{
    portENTER_CRITICAL(&s_lock);
    uint32_t b = s_buttons;
    s_buttons = 0;
    portEXIT_CRITICAL(&s_lock);
    return b;
}

static void rx_cb(const poom_espnow_rx_frame_t *frame, void *ctx)
{
    (void)ctx;
    lab_packet_t p;
    if (!frame || frame->len != sizeof(p)) return;
    memcpy(&p, frame->data, sizeof(p));
    if (p.magic != LAB_MAGIC || p.token == 0 ||
        (p.role != LAB_SOURCE && p.role != LAB_MONITOR) ||
        p.generated > LAB_MAX_EVENTS || p.acknowledged > LAB_MAX_EVENTS) return;
    portENTER_CRITICAL(&s_lock);
    if (s_rx_enabled)
    {
        s_rx.packet = p;
        memcpy(s_rx.mac, frame->src_mac, sizeof(s_rx.mac));
        s_have_rx = true;
    }
    portEXIT_CRITICAL(&s_lock);
}

static bool take_rx(lab_rx_t *out)
{
    portENTER_CRITICAL(&s_lock);
    bool got = s_have_rx;
    if (got) *out = s_rx;
    s_have_rx = false;
    portEXIT_CRITICAL(&s_lock);
    return got;
}

static bool log_event(uint32_t token, const char *event, uint32_t value)
{
    if (!sd_card_is_mounted() && sd_card_mount_lean() != ESP_OK) return false;
    (void)mkdir(LAB_LOG_DIR, 0777);
    FILE *f = fopen(LAB_LOG_PATH, "a");
    if (!f) return false;
    bool ok = fprintf(f, "%lu,%lu,%s,%lu\n",
                      (unsigned long)now_ms(), (unsigned long)token,
                      event, (unsigned long)value) > 0;
    if (fclose(f) != 0) ok = false;
    return ok;
}

static void draw_session(const lab_packet_t *mine, const lab_packet_t *peer,
                         bool connected, bool sd_ok, bool sd_tried)
{
    char text[24];
    draw_header();
    line_at(13, mine->role == LAB_SOURCE ? "SIM SOURCE" : "SIM MONITOR");
    if (!connected) line_at(24, "Waiting for partner");
    else if (peer->role == mine->role) line_at(24, "Pick opposite role");
    else
    {
        uint32_t generated = mine->role == LAB_SOURCE ? mine->generated : peer->generated;
        uint32_t ack = mine->role == LAB_SOURCE ? peer->acknowledged : mine->acknowledged;
        (void)snprintf(text, sizeof(text), "Events:%lu Ack:%lu",
                       (unsigned long)generated, (unsigned long)ack);
        line_at(24, text);
    }
    line_at(36, sd_tried ? (sd_ok ? "SIM log: saved" : "SIM log: SD error") : "SIM data only");
    line_at(47, "UP/DN:ROLE");
    line_at(56, mine->role == LAB_SOURCE ? "A:EVENT      B:EXIT" : "A:ACK        B:EXIT");
    poom_arduboy_display();
}

static void resume_menu(void)
{
    const uint8_t token = 1;
    (void)poom_sbus_publish(LAB_RESUME_TOPIC, &token, sizeof(token), 0U);
}

static void lab_task(void *arg)
{
    (void)arg;
    bool subscribed = false;
    bool owned_radio = false;
    bool callback_registered = false;
    bool sd_ok = false;
    bool sd_tried = false;
    uint8_t peer_mac[6] = {0};
    uint32_t last_rx = 0;
    uint32_t last_send = 0;
    lab_packet_t mine = { .magic = LAB_MAGIC, .role = LAB_SOURCE };
    lab_packet_t peer = {0};
    do { mine.token = esp_random(); } while (!mine.token);

    (void)take_buttons();
    subscribed = poom_sbus_subscribe_cb("input/button", button_cb, (void *)s_user);
    if (!subscribed)
    {
        status("Input unavailable", "Returning...");
        vTaskDelay(pdMS_TO_TICKS(1000));
        goto done;
    }
    status("Simulation only", "A:START  B:EXIT");
    for (;;)
    {
        uint32_t b = take_buttons();
        if (b & (1UL << BUTTON_B)) goto done;
        if (b & (1UL << BUTTON_A)) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    if (poom_espnow_is_running())
    {
        status("Radio already in use", "Returning...");
        vTaskDelay(pdMS_TO_TICKS(1500));
        goto done;
    }
    status("Starting ESP-NOW", "Simulation only");
    (void)poom_wifi_ctrl_deinit();
    poom_espnow_config_t cfg;
    poom_espnow_config_default(&cfg);
    cfg.channel = LAB_CHANNEL;
    cfg.add_broadcast_peer = true;
    portENTER_CRITICAL(&s_lock);
    s_rx_enabled = true;
    s_have_rx = false;
    portEXIT_CRITICAL(&s_lock);
    poom_espnow_register_rx_cb(rx_cb, NULL);
    callback_registered = true;
    esp_err_t err = poom_espnow_start(&cfg);
    owned_radio = poom_espnow_is_running();
    if (err != ESP_OK)
    {
        if (!owned_radio) (void)poom_wifi_ctrl_deinit();
        status("ESP-NOW failed", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(2000));
        goto done;
    }
    owned_radio = true;
    (void)take_buttons();

    for (;;)
    {
        uint32_t now = now_ms();
        if (peer.token && now - last_rx > LAB_TIMEOUT_MS)
        {
            memset(&peer, 0, sizeof(peer));
            mine.echo = 0;
            mine.acknowledged = 0;
        }
        lab_rx_t incoming;
        if (take_rx(&incoming) && incoming.packet.token != mine.token &&
            (!peer.token || memcmp(peer_mac, incoming.mac, 6) == 0))
        {
            if (peer.token != incoming.packet.token)
            {
                mine.acknowledged = 0;
                memcpy(peer_mac, incoming.mac, sizeof(peer_mac));
            }
            if (mine.role == LAB_MONITOR && incoming.packet.role == LAB_SOURCE &&
                incoming.packet.echo == mine.token && incoming.packet.generated > peer.generated)
            {
                sd_tried = true;
                sd_ok = log_event(mine.token, "SIM_RECEIVED", incoming.packet.generated);
            }
            peer = incoming.packet;
            mine.echo = peer.token;
            last_rx = now;
        }

        bool connected = peer.token && peer.echo == mine.token;
        uint32_t b = take_buttons();
        if (b & (1UL << BUTTON_B)) break;
        if (b & ((1UL << BUTTON_UP) | (1UL << BUTTON_DOWN)))
        {
            mine.role = mine.role == LAB_SOURCE ? LAB_MONITOR : LAB_SOURCE;
            mine.acknowledged = 0;
        }
        if (connected && mine.role != peer.role && (b & (1UL << BUTTON_A)))
        {
            if (mine.role == LAB_SOURCE && mine.generated < LAB_MAX_EVENTS)
            {
                ++mine.generated;
                sd_tried = true;
                sd_ok = log_event(mine.token, "SIM_GENERATED", mine.generated);
            }
            else if (mine.role == LAB_MONITOR && mine.acknowledged < peer.generated)
            {
                mine.acknowledged = peer.generated;
                sd_tried = true;
                sd_ok = log_event(mine.token, "SIM_ACKNOWLEDGED", mine.acknowledged);
            }
        }
        if (now - last_send >= LAB_SEND_MS || b)
        {
            last_send = now;
            (void)poom_espnow_send(s_bcast, &mine, sizeof(mine));
        }
        draw_session(&mine, &peer, connected, sd_ok, sd_tried);
        vTaskDelay(pdMS_TO_TICKS(100));
    }

done:
    portENTER_CRITICAL(&s_lock);
    s_rx_enabled = false;
    s_have_rx = false;
    portEXIT_CRITICAL(&s_lock);
    if (callback_registered) poom_espnow_register_rx_cb(NULL, NULL);
    if (owned_radio) (void)poom_espnow_stop();
    if (subscribed) (void)poom_sbus_unsubscribe_cb("input/button", button_cb, (void *)s_user);
    s_running = false;
    resume_menu();
    vTaskDelete(NULL);
}

void menu_poom_party_lab_init(void)
{
    if (s_running) return;
    s_running = true;
    if (xTaskCreate(lab_task, "poom_party_lab", 6144U, NULL, 4U, NULL) != pdPASS)
    {
        s_running = false;
        status("Task create failed", "Returning...");
        vTaskDelay(pdMS_TO_TICKS(1000));
        resume_menu();
    }
}
