// SPDX-License-Identifier: MIT
// Device glue: buttons in, frames out. The game itself lives in cl_*.c.
#include "poom_cyberlab.h"
#include "Arduboy2.h"
#include "bsp_pong.h"
#include "button_driver.h"
#include "cl_fx.h"
#include "cl_ui.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c.h"
#include "input_events.h"
#include "poom_sbus.h"
#include <string.h>

// The callback touches only static storage, even during unsubscription.
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static bool active;
static TaskHandle_t game_task;

// Presses queue up so quick taps aren't lost while a frame is drawing.
enum
{
    KEYQ = 8
};
static int8_t keyq[KEYQ];
static uint8_t qhead, qlen;
static bool a_long, b_down, b_used;

static void push_key(int key)
{
    if(qlen < KEYQ)
    {
        keyq[(qhead + qlen) % KEYQ] = (int8_t)key;
        qlen++;
    }
}

static int pop_key(void)
{
    int key = -1;
    portENTER_CRITICAL(&lock);
    if(qlen)
    {
        key   = keyq[qhead];
        qhead = (uint8_t)((qhead + 1) % KEYQ);
        qlen--;
    }
    portEXIT_CRITICAL(&lock);
    return key;
}

// Arrows act the moment they go down rather than waiting for a click to
// be confirmed. A acts on release unless it was held for help. B acts on
// release unless Up/Down were pressed while it was held, which scrolls.
static void button(const poom_sbus_msg_t* msg, void* ctx)
{
    (void)ctx;
    button_event_msg_t ev;
    if(!msg || msg->len < sizeof(ev))
        return;
    memcpy(&ev, msg->data, sizeof(ev));
    bool down = ev.event == BUTTON_PRESS_DOWN;
    int key   = -1;
    portENTER_CRITICAL(&lock);
    switch(ev.button)
    {
        case BUTTON_A:
            if(down)
                a_long = false;
            else if(ev.event == BUTTON_LONG_PRESS_START)
            {
                a_long = true;
                key    = CK_HOLD_A;
            }
            else if(ev.event == BUTTON_PRESS_UP && !a_long)
                key = CK_A;
            break;
        case BUTTON_B:
            if(down)
            {
                b_down = true;
                b_used = false;
            }
            else if(ev.event == BUTTON_PRESS_UP)
            {
                if(b_down && !b_used)
                    key = CK_B;
                b_down = false;
            }
            break;
        case BUTTON_UP:
        case BUTTON_DOWN:
            if(down)
            {
                bool up = ev.button == BUTTON_UP;
                if(b_down)
                {
                    b_used = true;
                    key    = up ? CK_SCROLL_UP : CK_SCROLL_DOWN;
                }
                else
                    key = up ? CK_UP : CK_DOWN;
            }
            break;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if(down)
            {
                b_used = b_down; // a B held for this isn't also a tap
                key    = ev.button == BUTTON_LEFT ? CK_LEFT : CK_RIGHT;
            }
            break;
        default:
            break;
    }
    if(key >= 0 && active)
        push_key(key);
    TaskHandle_t task = game_task;
    portEXIT_CRITICAL(&lock);
    if(key >= 0 && task)
        xTaskNotifyGive(task); // wake the game loop now, not at its next poll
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
    active    = false;
    game_task = NULL;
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
    // The screen takes 400 kHz, as in the POOM's other games, which makes
    // the rain about four times smoother. Hold Down while CyberLab starts to
    // stay at the usual 100 kHz.
    if(gpio_get_level(PIN_NUM_DOWN) != 0)
        (void)i2c_set_device_speed(0x3C, 400000); // the OLED's address
    memset(s->shown, 0xFF, sizeof s->shown);
    (void)cl_fx_load(&g->set);
    cl_fx_start(&g->set);
    ESP_LOGI("CyberLab", "terminal edition started");
    for(;;)
    {
        bool quit = false;
        for(int key; !quit && (key = pop_key()) >= 0;)
            quit = !cl_game_key(g, (ClKey)key);
        if(quit)
            break;
        cl_game_tick(g, now_ms());
        if(g->set_dirty)
        {
            g->set_dirty = false;
            cl_fx_settings(&g->set);
            cl_fx_save(&g->set);
        }
        cl_fx_play(cl_game_take_sfx(g));
        cl_fx_cursor(cl_game_cursor_lit(g));
        cl_game_draw(g);
        // The screen link is slow (a whole frame takes ~90 ms at 100 kHz),
        // so only the 8-pixel-tall pages that changed are sent.
        uint8_t* out = poom_arduboy_get_buffer();
        for(uint8_t page = 0; page < CL_H / 8; page++)
        {
            unsigned at = (unsigned)page * CL_W;
            if(memcmp(g->fb + at, s->shown + at, CL_W))
            {
                memcpy(out + at, g->fb + at, CL_W);
                poom_arduboy_display_page(page);
                memcpy(s->shown + at, g->fb + at, CL_W);
            }
        }
        // Animations run at 20 frames a second; a press wakes the loop at
        // once instead of waiting for the next poll.
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(cl_game_busy(g) ? 20 : 40) + 1);
    }
    ESP_LOGI("CyberLab", "exit");
    cl_fx_stop();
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
        active = true;
        qhead = qlen = 0;
        a_long = b_down = b_used = false;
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
            TaskHandle_t task = NULL;
            if(xTaskCreate(game, "cyberlab", 6144, s, 4, &task) == pdPASS)
            {
                portENTER_CRITICAL(&lock);
                game_task = task;
                portEXIT_CRITICAL(&lock);
                return true;
            }
            poom_sbus_unsubscribe_cb("input/button", button, NULL);
        }
    }
    release(s);
    return false;
}
