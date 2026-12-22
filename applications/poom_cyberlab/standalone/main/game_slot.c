// SPDX-License-Identifier: MIT
#include "Arduboy2.h"
#include "button_driver.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "input_events.h"
#include <string.h>

#ifndef CONFIG_SPIRAM
#error "CyberLab requires POOM PSRAM support"
#endif
#include "i2c.h"
#include "poom_cyberlab.h"
#include "poom_sbus.h"

static void game_finished(const poom_sbus_msg_t* msg, void* user)
{
    (void)msg;
    xTaskNotifyGive((TaskHandle_t)user);
}

static void reopen(const poom_sbus_msg_t* msg, void* user)
{
    button_event_msg_t ev;
    if(!msg || msg->len < sizeof ev)
        return;
    memcpy(&ev, msg->data, sizeof ev);
    if(ev.button == BUTTON_A && ev.event == BUTTON_SINGLE_CLICK)
        xTaskNotifyGive((TaskHandle_t)user);
}

// The launcher lives in ota_0. Only the integrated build can resume it
// in-process. The one-shot bootloader already selected it for next power-on.
static void closed_screen(void)
{
    poom_arduboy_clear();
    poom_arduboy_set_cursor(0, 0);
    poom_arduboy_print("CYBERLAB CLOSED");
    poom_arduboy_set_cursor(0, 20);
    poom_arduboy_print("Power off and on");
    poom_arduboy_set_cursor(0, 30);
    poom_arduboy_print("to return to POOM.");
    poom_arduboy_set_cursor(0, 52);
    poom_arduboy_print("A:Reopen CyberLab");
    poom_arduboy_display();
}

void app_main(void)
{
    ESP_LOGI("CyberLab", "Game Slot startup, reset reason %d",
             (int)esp_reset_reason());
    if(i2c_init() != I2C_STATUS_OK)
    {
        ESP_LOGE("CyberLab", "I2C startup failed");
        esp_restart();
    }
    poom_sbus_init();
    if(poom_sbus_start(4, 4096))
    {
        button_module_begin();
        // Ignore the button release from the launcher's confirmation.
        vTaskDelay(pdMS_TO_TICKS(350));
        if(poom_sbus_register_topic("poom/menu/resume") &&
           poom_sbus_subscribe_cb("poom/menu/resume", game_finished,
                                  xTaskGetCurrentTaskHandle()) &&
           poom_cyberlab_start())
        {
            TaskHandle_t self = xTaskGetCurrentTaskHandle();
            for(;;)
            {
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                closed_screen();
                if(!poom_sbus_subscribe_cb("input/button", reopen, self))
                    return;
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                poom_sbus_unsubscribe_cb("input/button", reopen, self);
                if(!poom_cyberlab_start())
                    return;
            }
        }
    }
    ESP_LOGE("CyberLab", "Game startup failed");
    esp_restart();
}
