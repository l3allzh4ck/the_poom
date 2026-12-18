/*
 * SPDX-License-Identifier: MIT
 *
 * Pocket Rocket for the POOM (standalone GAME SLOT image).
 *
 * Pocket Rocket is jaychugstein's Arduboy FX game (MIT, see jay/LICENSE).
 * jay/ holds his game unchanged; this file is the POOM side: it starts the
 * screen, reads the buttons, keeps the game at 60 frames a second, keeps the
 * high score in NVS and goes back to the POOM menu.
 *
 * Buttons: the POOM's A, B and arrows act as the Arduboy's.
 * Holding UP for 1.5 s goes back to the POOM menu (the game does not use UP),
 * and so does the LEFT + A + B exit combo of the main firmware.
 *
 * Going back is a restart: the game lives in its own slot (ota_1) and the
 * POOM bootloader starts the main firmware (ota_0) on the next boot.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "heap_memory_layout.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "Arduboy2.h"
#include "bsp_pong.h"
#include "i2c.h"
#include "oled_def.h"

#include "avr/eeprom.h"
#include "pr_hw.h"

/* Keep the LP-core exit watcher of the main firmware alive: its loop sits at
 * the top of LP RAM, so keep this game's heap out of that window. */
#define POOM_LPW_WINDOW_START 0x50003E00u
#define POOM_LPW_WINDOW_END   0x50003FC0u
SOC_RESERVE_MEMORY_REGION(POOM_LPW_WINDOW_START, POOM_LPW_WINDOW_END, poom_lpw_window_pocket_rocket);

#define OLED_FAST_HZ     (400000U)
#define EXIT_HOLD_US     (1500000LL)
#define YIELD_EVERY_US   (100000LL)
#define NVS_NS           "pocketrkt"

/* Arduboy button bits (same values as shim/Arduino.h). */
#define AB_UP    (128U)
#define AB_RIGHT (64U)
#define AB_LEFT  (32U)
#define AB_DOWN  (16U)
#define AB_A     (8U)
#define AB_B     (4U)

/* ---- Buttons ------------------------------------------------------------- */

typedef struct
{
    gpio_num_t pin;
    uint8_t bit;
} pr_btn_t;

static const pr_btn_t s_btns[] = {
    {PIN_NUM_UP, AB_UP},     {PIN_NUM_DOWN, AB_DOWN}, {PIN_NUM_LEFT, AB_LEFT},
    {PIN_NUM_RIGHT, AB_RIGHT}, {PIN_NUM_A, AB_A},     {PIN_NUM_B, AB_B},
};
#define PR_BTN_COUNT (sizeof(s_btns) / sizeof(s_btns[0]))

static void buttons_init_(void)
{
    uint64_t mask = 0;
    for (size_t i = 0; i < PR_BTN_COUNT; i++)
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

uint8_t pr_buttons(void)
{
    uint8_t held = 0U;
    for (size_t i = 0; i < PR_BTN_COUNT; i++)
    {
        if (gpio_get_level(s_btns[i].pin) == 0)
        {
            held |= s_btns[i].bit;
        }
    }
    return held;
}

/* ---- Screen ---------------------------------------------------------------- */
/* The game draws into its own buffer. A finished frame is copied into the
 * display module's buffer and a small task sends it over I2C, so the game is
 * not held up while the screen updates. */

static SemaphoreHandle_t s_disp_sem;
static volatile bool s_disp_busy;

static void disp_task_(void *arg)
{
    (void)arg;
    for (;;)
    {
        if (xSemaphoreTake(s_disp_sem, portMAX_DELAY) == pdTRUE)
        {
            poom_arduboy_display();
            s_disp_busy = false;
        }
    }
}

void pr_display(const uint8_t *frame)
{
    if (frame == NULL)
    {
        return;
    }
    if (s_disp_sem == NULL)
    {
        memcpy(poom_arduboy_get_buffer(), frame, PR_SCREEN_BYTES);
        poom_arduboy_display();
        return;
    }
    if (s_disp_busy)
    {
        return; /* still sending the last frame: skip this one */
    }
    memcpy(poom_arduboy_get_buffer(), frame, PR_SCREEN_BYTES);
    s_disp_busy = true;
    (void)xSemaphoreGive(s_disp_sem);
}

static void screen_init_(void)
{
    poom_arduboy_begin();

    /* The screen can take 400 kHz; hold DOWN while starting to keep 100 kHz. */
    vTaskDelay(pdMS_TO_TICKS(20));
    if ((pr_buttons() & AB_DOWN) == 0U)
    {
        (void)i2c_set_device_speed((uint8_t)OLED_I2C_ADDRESS_DEFAULT, OLED_FAST_HZ);
    }

    s_disp_sem = xSemaphoreCreateBinary();
    if (s_disp_sem != NULL)
    {
        if (xTaskCreate(disp_task_, "pr_disp", 4096, NULL, 2, NULL) != pdPASS)
        {
            vSemaphoreDelete(s_disp_sem);
            s_disp_sem = NULL; /* fall back to sending frames from the game loop */
        }
    }
}

/* ---- Exit -------------------------------------------------------------------- */

static void exit_to_menu_(void)
{
    /* Let a frame that is being sent finish, then show a blank screen. */
    for (int i = 0; (i < 50) && s_disp_busy; i++)
    {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    s_disp_sem = NULL;
    poom_arduboy_clear();
    poom_arduboy_display();
    vTaskDelay(pdMS_TO_TICKS(100));
    /* The POOM bootloader already armed ota_0 for this boot, so a restart
     * lands in the main firmware. */
    esp_restart();
}

static int64_t s_up_since;

static void check_exit_(int64_t now)
{
    if ((pr_buttons() & AB_UP) != 0U)
    {
        if (s_up_since == 0)
        {
            s_up_since = now;
        }
        else if ((now - s_up_since) >= EXIT_HOLD_US)
        {
            exit_to_menu_();
        }
    }
    else
    {
        s_up_since = 0;
    }
}

/* ---- Frame timing -------------------------------------------------------------- */

static int64_t s_frame_us = 1000000LL / 60;
static int64_t s_next_us;
static int64_t s_last_yield_us;

void pr_set_frame_rate(uint8_t fps)
{
    if (fps == 0U)
    {
        fps = 60U;
    }
    s_frame_us = 1000000LL / (int64_t)fps;
    s_next_us = esp_timer_get_time();
}

bool pr_next_frame(void)
{
    const int64_t now = esp_timer_get_time();
    check_exit_(now);
    if (now < s_next_us)
    {
        vTaskDelay(1);
        s_last_yield_us = now;
        return false;
    }
    s_next_us += s_frame_us;
    if ((now - s_next_us) > (4 * s_frame_us))
    {
        s_next_us = now + s_frame_us; /* far behind: start counting again */
    }
    if ((now - s_last_yield_us) > YIELD_EVERY_US)
    {
        /* Never run flat out for long, so the idle task (and its watchdog)
         * still gets to run. */
        vTaskDelay(1);
        s_last_yield_us = now;
    }
    return true;
}

/* ---- Saves --------------------------------------------------------------------- */
/* One NVS entry per EEPROM address, written only when the value changes. */

static void ee_key_(const uint32_t *addr, char *key, size_t len)
{
    (void)snprintf(key, len, "ee%u", (unsigned)((uintptr_t)addr & 0x3FFU));
}

uint32_t eeprom_read_dword(const uint32_t *addr)
{
    char key[16];
    uint32_t v = 0xFFFFFFFFUL; /* what an erased EEPROM reads */
    nvs_handle_t h;
    ee_key_(addr, key, sizeof(key));
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        if (nvs_get_u32(h, key, &v) != ESP_OK)
        {
            v = 0xFFFFFFFFUL;
        }
        nvs_close(h);
    }
    return v;
}

void eeprom_update_dword(uint32_t *addr, uint32_t value)
{
    if (eeprom_read_dword(addr) == value)
    {
        return;
    }
    char key[16];
    nvs_handle_t h;
    ee_key_(addr, key, sizeof(key));
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        (void)nvs_set_u32(h, key, value);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

/* ---- Main ---------------------------------------------------------------------- */

void app_main(void)
{
    buttons_init_();
    screen_init_();

    esp_err_t err = nvs_flash_init();
    (void)err; /* the high score just is not kept if this fails */

    s_next_us = esp_timer_get_time();
    pr_game_setup();
    for (;;)
    {
        pr_game_loop();
    }
}
