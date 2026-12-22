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

// Leaving goes back to POOM. The POOM bootloader already armed the main
// firmware (ota_0) for this boot, so a restart lands there.
static void leave_to_poom(void)
{
    poom_arduboy_clear();
    poom_arduboy_display();
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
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
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            leave_to_poom();
        }
    }
    ESP_LOGE("CyberLab", "Game startup failed");
    esp_restart();
}
