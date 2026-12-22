// SPDX-License-Identifier: MIT
// Sound and lights, played by a small task of their own so the game loop
// never waits on them. The buzzer is driven the way the POOM's other games
// drive it (LEDC PWM; the duty sets the volume) and the LEDs through the
// ws2812 driver.
#include "cl_fx.h"
#include "bsp_pong.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ws2812.h"
#include <string.h>

#define BUZ_MODE    LEDC_LOW_SPEED_MODE
#define BUZ_TIMER   LEDC_TIMER_0
#define BUZ_CHANNEL LEDC_CHANNEL_0

// ------------------------------------------------------------------ tunes
typedef struct
{
    uint16_t hz, ms; // hz 0: a rest; ms 0: the end
} Note;

static const Note n_key[]    = {{2200, 8}, {0, 0}};
// A low, very short pulse sounds like a dull click, like an old terminal
// printing text, rather than a beep.
static const Note n_type[]   = {{160, 4}, {0, 0}};
static const Note n_run[]    = {{1400, 16}, {1900, 22}, {0, 0}};
static const Note n_paw[]    = {{2637, 30}, {0, 30}, {2637, 30}, {0, 0}};
static const Note n_error[]  = {{220, 90}, {175, 140}, {0, 0}};
static const Note n_title[]  = {{523, 90}, {784, 90}, {1047, 220}, {0, 0}};
static const Note n_unlock[] = {{880, 70}, {1175, 70}, {1568, 70}, {2093, 160}, {0, 0}};
static const Note n_win[]    = {{1047, 110}, {1319, 110}, {1568, 110}, {2093, 240},
                                {0, 60},     {1568, 90},  {2093, 360}, {0, 0}};

// ------------------------------------------------------------------ lights
typedef enum
{
    L_NONE,
    L_FLASH, // full, fading out over the time
    L_PULSE, // breathes in and out
    L_BLINK  // short on/off blinks, 300 ms each
} LightKind;

typedef struct
{
    uint8_t kind, r, g, b;
    uint16_t ms;
} Light;

// Effects in priority order: a sound or light only replaces one that's
// playing when it matters at least as much.
static const struct
{
    uint16_t bit;
    const Note* tune;
    Light light;
} effects[] = {
    {SFX_WIN, n_win, {L_PULSE, 60, 255, 120, 3000}},
    {SFX_UNLOCK, n_unlock, {L_BLINK, 0, 255, 60, 900}},
    {SFX_TITLE, n_title, {L_PULSE, 0, 255, 60, 2000}},
    {SFX_ERROR, n_error, {L_FLASH, 255, 0, 0, 350}},
    {SFX_PAW, n_paw, {L_BLINK, 255, 140, 0, 600}},
    {SFX_RUN, n_run, {L_NONE, 0, 0, 0, 0}},
    {SFX_KEY, n_key, {L_NONE, 0, 0, 0, 0}},
    {SFX_TYPE, n_type, {L_NONE, 0, 0, 0, 0}},
};
enum
{
    EFFECTS = sizeof effects / sizeof effects[0]
};

// The piezo's loudness doesn't follow the PWM duty in a straight line, and
// above 25% duty its overtone weakens, so a higher setting can sound quieter.
// These steps stay at or below 25% duty (2048 of 8192) and each one is about
// 5 dB louder than the last, the same curve as Fox Hunt's volume table.
static const uint16_t volume_duty[6] = {0, 184, 328, 590, 1065, 2048}; // of 8192
static const uint8_t bright_level[6] = {0, 6, 16, 40, 90, 180};

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static ClSettings set;
static uint16_t asked;           // SFX_* waiting for the task
static volatile bool quit, done; // stop request and the task's answer
static volatile bool cursor_lit; // the opening's cursor is showing
static bool buzzer_ok, leds_ok;
static ws2812_strip_t strip;

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static void buzzer(uint16_t hz, unsigned volume)
{
    if(!buzzer_ok)
        return;
    if(!hz || !volume)
    {
        (void)ledc_set_duty(BUZ_MODE, BUZ_CHANNEL, 0);
        (void)ledc_update_duty(BUZ_MODE, BUZ_CHANNEL);
        return;
    }
    (void)ledc_set_freq(BUZ_MODE, BUZ_TIMER, hz);
    (void)ledc_set_duty(BUZ_MODE, BUZ_CHANNEL, volume_duty[volume > 5 ? 5 : volume]);
    (void)ledc_update_duty(BUZ_MODE, BUZ_CHANNEL);
}

static void leds(uint8_t r, uint8_t g, uint8_t b)
{
    if(!leds_ok)
        return;
    ws2812_fill(&strip, r, g, b, 0);
    (void)ws2812_show(&strip);
}

// How strong a light effect is at t ms in, out of 256.
static unsigned light_level(const Light* l, unsigned t)
{
    if(t >= l->ms)
        return 0;
    switch(l->kind)
    {
        case L_FLASH:
            return 256u * (l->ms - t) / l->ms;
        case L_PULSE:
        {
            unsigned p = t % 1000u; // one breath a second
            return p < 500 ? p * 256u / 500u : (1000u - p) * 256u / 500u;
        }
        case L_BLINK:
            return (t / 150u) % 2u == 0 ? 256u : 0u;
        default:
            return 0;
    }
}

static void fx_task(void* arg)
{
    (void)arg;
    int tune = -1, light = -1; // index into effects, -1 when idle
    unsigned note = 0;
    int64_t note_end = 0, light_start = 0, last_led = 0;
    unsigned last_level = 999;
    while(!quit)
    {
        portENTER_CRITICAL(&lock);
        uint16_t want = asked;
        asked         = 0;
        ClSettings s  = set;
        portEXIT_CRITICAL(&lock);
        int64_t now = now_us();
        for(int i = 0; i < (int)EFFECTS && want; i++)
            if(want & effects[i].bit)
            {
                if(s.sound && (tune < 0 || i <= tune))
                {
                    tune     = i;
                    note     = 0;
                    note_end = now;
                }
                if(s.lights && effects[i].light.kind != L_NONE && (light < 0 || i <= light))
                {
                    light       = i;
                    light_start = now;
                }
                break; // the most important one wins
            }
        if(!s.sound && tune >= 0)
        {
            tune = -1;
            buzzer(0, 0);
        }
        if(tune >= 0 && now >= note_end)
        {
            const Note* n = &effects[tune].tune[note];
            if(!n->ms)
            {
                tune = -1;
                buzzer(0, 0);
            }
            else
            {
                buzzer(n->hz, s.volume);
                note_end = now + (int64_t)n->ms * 1000;
                note++;
            }
        }
        // Lights change at most every 20 ms.
        if(now - last_led >= 20000)
        {
            last_led       = now;
            unsigned level = 0;
            const Light* l = light >= 0 ? &effects[light].light : NULL;
            if(l && s.lights)
                level = light_level(l, (unsigned)((now - light_start) / 1000));
            if(l && !level && now - light_start >= (int64_t)l->ms * 1000)
                light = -1;
            if(leds_ok)
                ws2812_set_brightness(&strip, bright_level[s.bright > 5 ? 5 : s.bright]);
            // With no effect playing, the first LED follows the opening's
            // blinking cursor.
            bool cur = !(l && level) && cursor_lit && s.lights;
            if(cur)
                level = 1000;
            if(level != last_level)
            {
                last_level = level;
                if(cur && leds_ok)
                {
                    ws2812_fill(&strip, 0, 0, 0, 0);
                    ws2812_set_pixel(&strip, 0, 0, 255, 60, 0);
                    (void)ws2812_show(&strip);
                }
                else if(l && level)
                    leds((uint8_t)(l->r * level / 256u), (uint8_t)(l->g * level / 256u),
                         (uint8_t)(l->b * level / 256u));
                else
                    leds(0, 0, 0);
            }
        }
        vTaskDelay(1);
    }
    buzzer(0, 0);
    leds(0, 0, 0);
    done = true;
    vTaskDelete(NULL);
}

void cl_fx_start(const ClSettings* s)
{
    portENTER_CRITICAL(&lock);
    set   = *s;
    asked = 0;
    portEXIT_CRITICAL(&lock);
    const ledc_timer_config_t timer = {
        .speed_mode      = BUZ_MODE,
        .timer_num       = BUZ_TIMER,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .freq_hz         = 2000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t channel = {
        .gpio_num   = PIN_NUM_BUZZER,
        .speed_mode = BUZ_MODE,
        .channel    = BUZ_CHANNEL,
        .timer_sel  = BUZ_TIMER,
        .duty       = 0,
        .hpoint     = 0,
    };
    buzzer_ok = ledc_timer_config(&timer) == ESP_OK && ledc_channel_config(&channel) == ESP_OK;
    leds_ok   = ws2812_init(&strip, PIN_NUM_WS2812, PIN_NUM_LEDS, false, 10 * 1000 * 1000) ==
              ESP_OK;
    leds(0, 0, 0);
    quit = done = false;
    if(xTaskCreate(fx_task, "cyberlab_fx", 3072, NULL, 3, NULL) != pdPASS)
        done = true;
}

void cl_fx_settings(const ClSettings* s)
{
    portENTER_CRITICAL(&lock);
    set = *s;
    portEXIT_CRITICAL(&lock);
}

void cl_fx_play(uint16_t sfx)
{
    if(!sfx)
        return;
    portENTER_CRITICAL(&lock);
    asked |= sfx;
    portEXIT_CRITICAL(&lock);
}

void cl_fx_cursor(bool lit)
{
    cursor_lit = lit;
}

void cl_fx_stop(void)
{
    cursor_lit = false;
    quit = true;
    for(int i = 0; i < 50 && !done; i++)
        vTaskDelay(pdMS_TO_TICKS(10) + 1);
    if(leds_ok)
        ws2812_deinit(&strip);
    leds_ok = buzzer_ok = false;
}

// ------------------------------------------------------------------ saved settings
static bool nvs_ready(void)
{
    // Only use NVS that's already usable; never erase it from a game.
    esp_err_t e = nvs_flash_init();
    return e == ESP_OK;
}

bool cl_fx_load(ClSettings* s)
{
    nvs_handle_t h;
    if(!nvs_ready() || nvs_open("cyberlab", NVS_READONLY, &h) != ESP_OK)
        return false;
    uint8_t v[4];
    size_t len = sizeof v;
    bool ok    = nvs_get_blob(h, "set", v, &len) == ESP_OK && len == sizeof v &&
              v[2] >= 1 && v[2] <= 5 && v[3] >= 1 && v[3] <= 5;
    nvs_close(h);
    if(ok)
        *s = (ClSettings){v[0] != 0, v[1] != 0, v[2], v[3]};
    return ok;
}

void cl_fx_save(const ClSettings* s)
{
    nvs_handle_t h;
    if(!nvs_ready() || nvs_open("cyberlab", NVS_READWRITE, &h) != ESP_OK)
        return;
    const uint8_t v[4] = {s->sound, s->lights, s->volume, s->bright};
    if(nvs_set_blob(h, "set", v, sizeof v) == ESP_OK)
        (void)nvs_commit(h);
    nvs_close(h);
}
