// SPDX-License-Identifier: MIT
// Device glue: buttons in, frames out. The game itself lives in cl_*.c.
#include "poom_cyberlab.h"
#include "Arduboy2.h"
#include "button_driver.h"
#include "cl_ui.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "input_events.h"
#include "poom_sbus.h"
#include <string.h>

// The callback touches only static storage, even during unsubscription.
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static bool active;
static int pending = -1;

static void button(const poom_sbus_msg_t* msg, void* ctx)
{
    (void)ctx;
    button_event_msg_t ev;
    if(!msg || msg->len < sizeof(ev))
        return;
    memcpy(&ev, msg->data, sizeof(ev));
    bool held = ev.button == BUTTON_A && ev.event == BUTTON_LONG_PRESS_START;
    if(!held && ev.event != BUTTON_SINGLE_CLICK)
        return;
    int key;
    switch(ev.button)
    {
        case BUTTON_A:
            key = held ? CK_HOLD_A : CK_A;
            break;
        case BUTTON_B:
            key = CK_B;
            break;
        case BUTTON_LEFT:
            key = CK_LEFT;
            break;
        case BUTTON_RIGHT:
            key = CK_RIGHT;
            break;
        case BUTTON_UP:
            key = CK_UP;
            break;
        case BUTTON_DOWN:
            key = CK_DOWN;
            break;
        default:
            return;
    }
    portENTER_CRITICAL(&lock);
    if(pending == -1)
        pending = key;
    portEXIT_CRITICAL(&lock);
}

typedef struct
{
    ClGame game;
    uint8_t shown[CL_FB]; // last frame sent, to skip identical frames
} Session;

static void release(Session* s)
{
    heap_caps_free(s);
    portENTER_CRITICAL(&lock);
    active = false;
    portEXIT_CRITICAL(&lock);
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void game(void* arg)
{
    Session* s = arg;
    ClGame* g  = &s->game;
    poom_arduboy_begin();
    poom_arduboy_set_text_size(1);
    memset(s->shown, 0xFF, sizeof s->shown);
    ESP_LOGI("CyberLab", "terminal edition started");
    for(;;)
    {
        portENTER_CRITICAL(&lock);
        int key = pending;
        pending = -1;
        portEXIT_CRITICAL(&lock);
        if(key >= 0 && !cl_game_key(g, (ClKey)key))
            break;
        cl_game_tick(g, now_ms());
        cl_game_draw(g);
        // Only talk to the screen when the picture changed.
        if(memcmp(g->fb, s->shown, CL_FB))
        {
            memcpy(poom_arduboy_get_buffer(), g->fb, CL_FB);
            poom_arduboy_display();
            memcpy(s->shown, g->fb, CL_FB);
        }
        // Animations run at 20 frames a second; idle screens poll a bit
        // slower but still react to a press within 50 ms.
        vTaskDelay(pdMS_TO_TICKS(cl_game_busy(g) ? 20 : 40) + 1);
    }
    ESP_LOGI("CyberLab", "exit");
    poom_sbus_unsubscribe_cb("input/button", button, NULL);
    release(s);
    const uint8_t token = 1;
    poom_sbus_publish("poom/menu/resume", &token, sizeof(token), portMAX_DELAY);
    vTaskDelete(NULL);
}

bool poom_cyberlab_start(void)
{
    portENTER_CRITICAL(&lock);
    bool busy = active;
    if(!busy)
    {
        active  = true;
        pending = -1;
    }
    portEXIT_CRITICAL(&lock);
    if(busy)
        return false;

    Session* s =
        heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(s)
    {
        cl_game_init(&s->game, esp_random());
        if(poom_sbus_subscribe_cb("input/button", button, NULL))
        {
            if(xTaskCreate(game, "cyberlab", 6144, s, 4, NULL) == pdPASS)
                return true;
            poom_sbus_unsubscribe_cb("input/button", button, NULL);
        }
    }
    release(s);
    return false;
}
