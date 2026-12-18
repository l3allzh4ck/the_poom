/*
 * SPDX-License-Identifier: MIT
 *
 * The POOM side of the Arduboy adapter (see jh_hw.h): screen, buttons,
 * buzzer, clock, saves and the way back to the POOM menu, for Jay's games
 * built as standalone GAME SLOT images.
 *
 * Screen: the game's finished frame is copied into a pending buffer and a
 * small task sends it over I2C, only the bytes that changed. The newest
 * frame is always the one sent, so a still screen is never lost.
 *
 * Buttons: the POOM's A, B and arrows act as the Arduboy's.
 * Holding LEFT + A + B for 1 s goes back to the POOM menu (the exit combo of
 * the main firmware). Going back is a restart: the game lives in its own
 * slot (ota_1) and the POOM bootloader starts the main firmware next.
 *
 * Saves: each game keeps its Arduboy EEPROM (and FX save block) as NVS blobs
 * in a namespace named after the game.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "heap_memory_layout.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "bsp_pong.h"
#include "i2c.h"
#include "oled_def.h"
#include "oled_driver.h"
#include "oled_transport.h"

#include "jay_game_cfg.h"
#include "jh_hw.h"

/* Keep the LP-core exit watcher of the main firmware alive: its loop sits at
 * the top of LP RAM, so keep this game's heap out of that window. */
#define POOM_LPW_WINDOW_START 0x50003E00u
#define POOM_LPW_WINDOW_END   0x50003FC0u
SOC_RESERVE_MEMORY_REGION(POOM_LPW_WINDOW_START, POOM_LPW_WINDOW_END, poom_lpw_window_jay_games);

#define SCREEN_W        (128)
#define SCREEN_PAGES    (8)
#define OLED_FAST_HZ    (400000U)
#define EXIT_HOLD_MS    (1000U)
#define YIELD_EVERY_US  (100000LL)

/* Arduboy button bits (same values as shim/Arduboy2.h). */
#define AB_UP    (128U)
#define AB_RIGHT (64U)
#define AB_LEFT  (32U)
#define AB_DOWN  (16U)
#define AB_A     (8U)
#define AB_B     (4U)
#define EXIT_COMBO (AB_LEFT | AB_A | AB_B)

#define BUZ_MODE     LEDC_LOW_SPEED_MODE
#define BUZ_TIMER    LEDC_TIMER_0
#define BUZ_CHANNEL  LEDC_CHANNEL_0
#define BUZ_DUTY_ON  (4096U) /* half of 13 bits */
#define BUZ_MIN_HZ   (31U)
#define BUZ_MAX_HZ   (8000U)

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void jh_lock(void)
{
    portENTER_CRITICAL(&s_mux);
}

void jh_unlock(void)
{
    portEXIT_CRITICAL(&s_mux);
}

/* ---- Clock ----------------------------------------------------------------- */

static int64_t s_last_yield_us;

/* Never run flat out for long, so the idle task (and its watchdog) runs. */
static void maybe_yield_(void)
{
    const int64_t now = esp_timer_get_time();
    if ((now - s_last_yield_us) > YIELD_EVERY_US)
    {
        s_last_yield_us = now;
        vTaskDelay(1);
    }
}

uint32_t jh_millis(void)
{
    maybe_yield_();
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

uint32_t jh_micros(void)
{
    return (uint32_t)esp_timer_get_time();
}

void jh_delay_ms(uint32_t ms)
{
    s_last_yield_us = esp_timer_get_time();
    vTaskDelay((ms == 0U) ? 1 : pdMS_TO_TICKS(ms));
}

void jh_idle(void)
{
    s_last_yield_us = esp_timer_get_time();
    vTaskDelay(1);
}

uint32_t jh_random_seed(void)
{
    return esp_random();
}

/* ---- Buttons ----------------------------------------------------------------- */

typedef struct
{
    gpio_num_t pin;
    uint8_t bit;
} jh_btn_t;

static const jh_btn_t s_btns[] = {
    {PIN_NUM_UP, AB_UP},       {PIN_NUM_DOWN, AB_DOWN}, {PIN_NUM_LEFT, AB_LEFT},
    {PIN_NUM_RIGHT, AB_RIGHT}, {PIN_NUM_A, AB_A},       {PIN_NUM_B, AB_B},
};
#define JH_BTN_COUNT (sizeof(s_btns) / sizeof(s_btns[0]))

static void buttons_init_(void)
{
    uint64_t mask = 0;
    for (size_t i = 0; i < JH_BTN_COUNT; i++)
    {
        mask |= (1ULL << s_btns[i].pin);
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

static uint8_t read_buttons_(void)
{
    uint8_t held = 0U;
    for (size_t i = 0; i < JH_BTN_COUNT; i++)
    {
        if (gpio_get_level(s_btns[i].pin) == 0)
        {
            held |= s_btns[i].bit;
        }
    }
    return held;
}

uint8_t jh_buttons(void)
{
    maybe_yield_();
    return read_buttons_();
}

/* ---- Screen ------------------------------------------------------------------ */

static oled_driver_t s_dev;
static uint8_t s_pending[JH_SCREEN_BYTES]; /* newest frame from the game */
static uint8_t s_send[JH_SCREEN_BYTES];    /* frame being sent */
static uint8_t s_shadow[JH_SCREEN_BYTES];  /* what the screen shows now */
static bool s_shadow_valid;
static bool s_frame_waiting;
static volatile int s_invert_req = -1;     /* -1 = no change asked */
static SemaphoreHandle_t s_frame_mutex;    /* guards s_pending */
static SemaphoreHandle_t s_i2c_mutex;      /* one sender on the screen at a time */
static SemaphoreHandle_t s_disp_sem;       /* wakes the screen task */
static volatile bool s_exiting;

/* Send the changed spans of one page; short unchanged gaps are included,
 * because opening a new range costs an I2C command. */
static void send_page_(int page, const uint8_t *data)
{
    const uint8_t merge_gap = 7U;
    uint8_t *shadow = &s_shadow[(size_t)page * SCREEN_W];
    if (!s_shadow_valid)
    {
        oled_transport_display_image(&s_dev, page, 0, data, SCREEN_W);
        memcpy(shadow, data, SCREEN_W);
        return;
    }
    uint8_t column = 0U;
    while (column < SCREEN_W)
    {
        while ((column < SCREEN_W) && (data[column] == shadow[column]))
        {
            ++column;
        }
        if (column >= SCREEN_W)
        {
            break;
        }
        const uint8_t start = column;
        uint8_t last_changed = column++;
        while (column < SCREEN_W)
        {
            if (data[column] != shadow[column])
            {
                last_changed = column;
            }
            else if ((uint8_t)(column - last_changed) > merge_gap)
            {
                break;
            }
            ++column;
        }
        const uint8_t width = (uint8_t)(last_changed - start + 1U);
        oled_transport_display_image(&s_dev, page, start, &data[start], width);
        memcpy(&shadow[start], &data[start], width);
    }
}

static void send_frame_(const uint8_t *frame)
{
    for (int page = 0; page < SCREEN_PAGES; page++)
    {
        send_page_(page, &frame[(size_t)page * SCREEN_W]);
    }
    s_shadow_valid = true;
}

static void send_invert_(bool inverted)
{
    const uint8_t cmd = inverted ? OLED_CMD_DISPLAY_INVERT : OLED_CMD_DISPLAY_NORMAL;
    oled_transport_send_commands(&s_dev, &cmd, 1);
}

static void disp_task_(void *arg)
{
    (void)arg;
    for (;;)
    {
        (void)xSemaphoreTake(s_disp_sem, portMAX_DELAY);
        if (s_exiting)
        {
            continue;
        }
        bool have_frame = false;
        (void)xSemaphoreTake(s_frame_mutex, portMAX_DELAY);
        if (s_frame_waiting)
        {
            memcpy(s_send, s_pending, JH_SCREEN_BYTES);
            s_frame_waiting = false;
            have_frame = true;
        }
        (void)xSemaphoreGive(s_frame_mutex);

        (void)xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
        const int inv = s_invert_req;
        if (inv >= 0)
        {
            s_invert_req = -1;
            send_invert_(inv != 0);
        }
        if (have_frame)
        {
            send_frame_(s_send);
        }
        (void)xSemaphoreGive(s_i2c_mutex);
    }
}

void jh_display(const uint8_t *frame)
{
    if ((frame == NULL) || s_exiting)
    {
        return;
    }
    if (s_disp_sem == NULL)
    {
        send_frame_(frame); /* no screen task: send from the game loop */
        return;
    }
    (void)xSemaphoreTake(s_frame_mutex, portMAX_DELAY);
    memcpy(s_pending, frame, JH_SCREEN_BYTES);
    s_frame_waiting = true;
    (void)xSemaphoreGive(s_frame_mutex);
    (void)xSemaphoreGive(s_disp_sem);
}

void jh_invert(bool inverted)
{
    if (s_disp_sem == NULL)
    {
        send_invert_(inverted);
        return;
    }
    s_invert_req = inverted ? 1 : 0;
    (void)xSemaphoreGive(s_disp_sem);
}

static void screen_init_(void)
{
    (void)i2c_init();
    (void)i2c_register_device((uint8_t)OLED_I2C_ADDRESS_DEFAULT);
    oled_driver_init(&s_dev, SCREEN_W, SCREEN_PAGES * 8);

    /* The screen can take 400 kHz; hold DOWN while starting to keep 100 kHz. */
    vTaskDelay(pdMS_TO_TICKS(20));
    if ((read_buttons_() & AB_DOWN) == 0U)
    {
        (void)i2c_set_device_speed((uint8_t)OLED_I2C_ADDRESS_DEFAULT, OLED_FAST_HZ);
    }

    memset(s_send, 0, sizeof(s_send));
    s_shadow_valid = false;
    send_frame_(s_send);

    s_frame_mutex = xSemaphoreCreateMutex();
    s_i2c_mutex = xSemaphoreCreateMutex();
    SemaphoreHandle_t sem = xSemaphoreCreateBinary();
    if ((s_frame_mutex != NULL) && (s_i2c_mutex != NULL) && (sem != NULL))
    {
        s_disp_sem = sem;
        if (xTaskCreate(disp_task_, "jay_disp", 4096, NULL, 2, NULL) != pdPASS)
        {
            s_disp_sem = NULL; /* fall back to sending frames from the game loop */
            vSemaphoreDelete(sem);
        }
    }
    else if (sem != NULL)
    {
        vSemaphoreDelete(sem);
    }
}

/* ---- Buzzer ------------------------------------------------------------------ */

static bool s_buzzer_ok;

static void buzzer_init_(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = BUZ_MODE,
        .timer_num = BUZ_TIMER,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .freq_hz = 1000U,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t channel = {
        .gpio_num = PIN_NUM_BUZZER,
        .speed_mode = BUZ_MODE,
        .channel = BUZ_CHANNEL,
        .timer_sel = BUZ_TIMER,
        .duty = 0U,
        .hpoint = 0,
    };
    s_buzzer_ok = (ledc_timer_config(&timer) == ESP_OK) && (ledc_channel_config(&channel) == ESP_OK);
}

void jh_buzzer(uint16_t hz)
{
    if (!s_buzzer_ok)
    {
        return;
    }
    if (hz == 0U)
    {
        (void)ledc_set_duty(BUZ_MODE, BUZ_CHANNEL, 0U);
        (void)ledc_update_duty(BUZ_MODE, BUZ_CHANNEL);
        return;
    }
    uint32_t f = hz;
    if (f < BUZ_MIN_HZ)
    {
        f = BUZ_MIN_HZ;
    }
    if (f > BUZ_MAX_HZ)
    {
        f = BUZ_MAX_HZ;
    }
    (void)ledc_set_freq(BUZ_MODE, BUZ_TIMER, f);
    (void)ledc_set_duty(BUZ_MODE, BUZ_CHANNEL, BUZ_DUTY_ON);
    (void)ledc_update_duty(BUZ_MODE, BUZ_CHANNEL);
}

/* ---- Exit -------------------------------------------------------------------- */

static TaskHandle_t s_exit_task;
static esp_timer_handle_t s_tick;

static void exit_task_(void *arg)
{
    (void)arg;
    (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    s_exiting = true;
    if (s_tick != NULL)
    {
        (void)esp_timer_stop(s_tick);
    }
    jh_buzzer(0);
    jay_before_exit(); /* keep a save the game has not written yet */

    /* Wait for a frame that is being sent, then show a blank screen. */
    if ((s_i2c_mutex == NULL) || (xSemaphoreTake(s_i2c_mutex, pdMS_TO_TICKS(300)) == pdTRUE))
    {
        memset(s_send, 0, sizeof(s_send));
        send_frame_(s_send);
        send_invert_(false);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    /* The POOM bootloader already armed ota_0 for this boot, so a restart
     * lands in the main firmware. */
    esp_restart();
}

/* ---- 1 ms tick: sound and the exit combo -------------------------------------- */

static void tick_cb_(void *arg)
{
    (void)arg;
    static uint32_t s_combo_ms;

    jay_sound_tick_1ms();

    if ((read_buttons_() & EXIT_COMBO) == EXIT_COMBO)
    {
        if (s_combo_ms < EXIT_HOLD_MS)
        {
            s_combo_ms++;
            if ((s_combo_ms == EXIT_HOLD_MS) && (s_exit_task != NULL))
            {
                xTaskNotifyGive(s_exit_task);
            }
        }
    }
    else
    {
        s_combo_ms = 0;
    }
}

/* ---- Saves ------------------------------------------------------------------- */

static bool s_nvs_ok;

static void nvs_init_(void)
{
    esp_err_t err = nvs_flash_init();
    /* Never erase NVS here: it holds the main firmware's settings too. */
    s_nvs_ok = (err == ESP_OK);
}

static size_t blob_load_(const char *key, uint8_t *buf, size_t len)
{
    size_t got = 0;
    nvs_handle_t h;
    if (!s_nvs_ok || (nvs_open(JAY_NVS_NS, NVS_READONLY, &h) != ESP_OK))
    {
        return 0;
    }
    size_t need = 0;
    if ((nvs_get_blob(h, key, NULL, &need) == ESP_OK) && (need > 0U) && (need <= len))
    {
        size_t n = need;
        if (nvs_get_blob(h, key, buf, &n) == ESP_OK)
        {
            got = n;
        }
    }
    nvs_close(h);
    return got;
}

static void blob_save_(const char *key, const uint8_t *buf, size_t len)
{
    nvs_handle_t h;
    if (!s_nvs_ok || (nvs_open(JAY_NVS_NS, NVS_READWRITE, &h) != ESP_OK))
    {
        return;
    }
    if (nvs_set_blob(h, key, buf, len) == ESP_OK)
    {
        (void)nvs_commit(h);
    }
    nvs_close(h);
}

void jh_eeprom_load(uint8_t *buf, size_t len)
{
    memset(buf, 0xFF, len); /* what an erased EEPROM reads */
    (void)blob_load_("eeprom", buf, len);
}

void jh_eeprom_save(const uint8_t *buf, size_t len)
{
    blob_save_("eeprom", buf, len);
}

size_t jh_fxsave_load(uint8_t *buf, size_t len)
{
    return blob_load_("fxsave", buf, len);
}

void jh_fxsave_save(const uint8_t *buf, size_t len)
{
    blob_save_("fxsave", buf, len);
}

/* ---- Start ------------------------------------------------------------------- */

void jh_init(void)
{
    buttons_init_();
    screen_init_();
    buzzer_init_();
    nvs_init_();

    (void)xTaskCreate(exit_task_, "jay_exit", 4096, NULL, 5, &s_exit_task);

    const esp_timer_create_args_t args = {
        .callback = tick_cb_,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "jay_tick",
        .skip_unhandled_events = true,
    };
    if (esp_timer_create(&args, &s_tick) == ESP_OK)
    {
        (void)esp_timer_start_periodic(s_tick, 1000);
    }
    s_last_yield_us = esp_timer_get_time();
}
