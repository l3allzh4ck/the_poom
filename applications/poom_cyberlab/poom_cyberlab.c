// SPDX-License-Identifier: MIT
#include "poom_cyberlab.h"
#include "Arduboy2.h"
#include "button_driver.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "home_art.h"
#include "input_events.h"
#include "level_art.h"
#include "notebook.h"
#include "poom_sbus.h"
#include "tool_art.h"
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
            key = held ? HOLD_A : ACCEPT;
            break;
        case BUTTON_B:
            key = BACK;
            break;
        case BUTTON_LEFT:
            key = PREV;
            break;
        case BUTTON_RIGHT:
            key = NEXT;
            break;
        case BUTTON_UP:
            key = UP;
            break;
        case BUTTON_DOWN:
            key = DOWN;
            break;
        default:
            return;
    }
    portENTER_CRITICAL(&lock);
    if(pending == -1)
        pending = key;
    portEXIT_CRITICAL(&lock);
}

static void release(Notebook* u)
{
    heap_caps_free(u);
    portENTER_CRITICAL(&lock);
    active = false;
    portEXIT_CRITICAL(&lock);
}

static void game(void* arg)
{
    Notebook* u = arg;
    poom_arduboy_begin();
    poom_arduboy_set_text_size(1);
    bool showing_win = false;
    for(;;)
    {
        render(u);
        poom_arduboy_clear();
        const bool banner = u->page != HOME;
        const bool desk   = u->page == BOOK && !u->records && !u->reading &&
                            u->red.screen == DESK && !u->red.unlock;
        for(int i = 0; i < 8; ++i)
        {
            // Spread the five menu rows evenly between the banner and footer.
            int y = desk && i >= 1 && i <= 5 ? 10 + 9 * (i - 1) : i * 8;
            if(u->page == LEVEL && i >= 2 && i <= 5)
                y = 13 + 10 * (i - 2);
            poom_arduboy_set_cursor(banner && i == 0 ? 1 : 0, y);
            poom_arduboy_print(u->lines[i]);
        }
        if(banner)
        {
            poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 8, INVERT);
            // Each vertical byte holds seven glyph pixels and a blank bottom
            // pixel. Move the blank above each row, including the footer
            // where the text printer would reject a cursor at y=57.
            uint8_t* pixels      = poom_arduboy_get_buffer();
            const unsigned first = desk || u->page == LEVEL ? 7 : 1;
            for(unsigned i = first * ARDUBOY_WIDTH;
                i < ARDUBOY_WIDTH * ARDUBOY_HEIGHT / 8; ++i)
                pixels[i] <<= 1;
        }
        if(u->page == LEVEL)
            poom_arduboy_draw_bitmap_rows(86, 8, level_art[u->row], 40, 48,
                                          false);
        if(u->page == HOME && !u->index_open)
        {
            poom_arduboy_draw_fast_hline(0, 10, 60, WHITE);
            poom_arduboy_draw_bitmap_rows(64, 0, home_art, 64, 64, false);
        }
        const bool animating = u->page == BOOK && !u->records && u->red.unlock;
        static const uint8_t frames[]    = {0, 1, 2, 1};
        static const uint32_t delay_us[] = {150000, 50000, 80000, 50000};
        unsigned phase                   = 0;
        int64_t next_frame = esp_timer_get_time() + delay_us[phase];
        if(animating)
            poom_arduboy_draw_bitmap_rows(64, 0, jump[0], 64, 64, false);
        poom_arduboy_display();
        // Drop rapid A clicks carried over from flag submission.
        if(u->page == WON && !u->records && !showing_win)
        {
            vTaskDelay(pdMS_TO_TICKS(800));
            portENTER_CRITICAL(&lock);
            if(pending == ACCEPT)
                pending = -1;
            portEXIT_CRITICAL(&lock);
        }
        showing_win = u->page == WON;
        int key;
        do
        {
            vTaskDelay(animating ? 1 : pdMS_TO_TICKS(20) + 1);
            if(animating && esp_timer_get_time() >= next_frame)
            {
                phase = (phase + 1) % 4;
                poom_arduboy_draw_bitmap_rows(64, 0, jump[frames[phase]], 64,
                                              64, false);
                poom_arduboy_display();
                // Keep OLED transfer time out of the 330 ms bounce period.
                next_frame += delay_us[phase];
            }
            portENTER_CRITICAL(&lock);
            key     = pending;
            pending = -1;
            portEXIT_CRITICAL(&lock);
        } while(key < 0);
        u->now = (uint32_t)(esp_timer_get_time() / 1000000);
        if(!press(u, (Key)key))
            break;
    }
    poom_sbus_unsubscribe_cb("input/button", button, NULL);
    release(u);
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

    Notebook* u =
        heap_caps_calloc(1, sizeof(*u), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(u)
    {
        u->seed = esp_random();
        if(poom_sbus_subscribe_cb("input/button", button, NULL))
        {
            if(xTaskCreate(game, "cyberlab", 6144, u, 4, NULL) == pdPASS)
                return true;
            poom_sbus_unsubscribe_cb("input/button", button, NULL);
        }
    }
    release(u);
    return false;
}
