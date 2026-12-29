// SPDX-License-Identifier: MIT
/*
 * RD-03D radar node link: Wi-Fi/ESP-NOW bring-up on channel 1, receive
 * queue, and the START/STOP commands.  Follows the same radio pattern as
 * the Wardriving Node app (poom_wifi_ctrl + raw esp_now).
 */
#include "rd03d_link.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "poom_wifi_ctrl.h"

#define RD03D_RX_QUEUE_LEN (32U) /* ~1 s of telemetry at 3 records / 100 ms */

static const char *TAG = "rd03d_link";

static volatile bool s_running = false;
static QueueHandle_t s_rx_q = NULL;
static char s_self_name[RD03D_NAME_MAX] = "POOM";
static volatile uint32_t s_dropped = 0U;

/* Wi-Fi task context: decode, queue, return. */
static void rd03d_rx_cb_(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    rd03d_rx_t item;
    QueueHandle_t q = s_rx_q;
    if(!s_running || q == NULL || info == NULL || info->src_addr == NULL || data == NULL || len <= 0) return;
    if(!rd03d_proto_decode(data, (size_t)len, &item.msg)) return;
    memcpy(item.mac, info->src_addr, sizeof(item.mac));
    item.rssi_dbm = (info->rx_ctrl != NULL) ? (int8_t)info->rx_ctrl->rssi : 0;
    if(xQueueSend(q, &item, 0U) != pdTRUE) ++s_dropped;
}

static bool rd03d_ensure_peer_(const uint8_t mac[6])
{
    esp_now_peer_info_t peer;
    esp_err_t err;
    if(esp_now_is_peer_exist(mac)) return true;
    memset(&peer, 0, sizeof(peer));
    memcpy(peer.peer_addr, mac, 6U);
    peer.channel = 0U; /* follow the current channel (1) */
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    err = esp_now_add_peer(&peer);
    if(err != ESP_OK && err != ESP_ERR_ESPNOW_EXIST) {
        ESP_LOGW(TAG, "add peer failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static bool rd03d_send_text_(const uint8_t mac[6], const char *text)
{
    rd03d_packet_t pkt;
    esp_err_t err = ESP_FAIL;
    if(!s_running || mac == NULL || !rd03d_ensure_peer_(mac)) return false;
    if(!rd03d_proto_build_message(&pkt, s_self_name, text)) return false;
    /* The node only accepts the full envelope, so always send all of it. */
    for(uint8_t attempt = 0U; attempt < 8U; ++attempt) {
        err = esp_now_send(mac, (const uint8_t *)&pkt, sizeof(pkt));
        if(err != ESP_ERR_ESPNOW_NO_MEM) break;
        vTaskDelay(1);
    }
    if(err != ESP_OK) ESP_LOGW(TAG, "send '%s' failed: %s", text, esp_err_to_name(err));
    return err == ESP_OK;
}

bool rd03d_link_start(void)
{
    uint8_t mac[6] = {0};
    if(s_running) return true;
    s_dropped = 0U;
    s_rx_q = xQueueCreate(RD03D_RX_QUEUE_LEN, sizeof(rd03d_rx_t));
    if(s_rx_q == NULL) return false;

    if(poom_wifi_ctrl_init_sta() != ESP_OK) goto fail_queue;
    (void)poom_wifi_ctrl_sta_disconnect();
    (void)esp_wifi_set_ps(WIFI_PS_NONE);
    if(esp_wifi_set_channel(RD03D_CHANNEL, WIFI_SECOND_CHAN_NONE) != ESP_OK) goto fail_wifi;
    if(esp_now_init() != ESP_OK) goto fail_wifi;

    if(esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK) {
        (void)snprintf(s_self_name, sizeof(s_self_name), "POOM-%02X%02X%02X", mac[3], mac[4], mac[5]);
    }
    s_running = true;
    if(esp_now_register_recv_cb(rd03d_rx_cb_) != ESP_OK) {
        s_running = false;
        (void)esp_now_deinit();
        goto fail_wifi;
    }
    ESP_LOGI(TAG, "listening on channel %u as %s", (unsigned)RD03D_CHANNEL, s_self_name);
    return true;

fail_wifi:
    (void)poom_wifi_ctrl_deinit();
fail_queue:
    vQueueDelete(s_rx_q);
    s_rx_q = NULL;
    ESP_LOGE(TAG, "radio start failed");
    return false;
}

void rd03d_link_stop(void)
{
    QueueHandle_t q;
    if(!s_running) return;
    s_running = false;
    (void)esp_now_unregister_recv_cb();
    (void)esp_now_deinit();
    (void)poom_wifi_ctrl_deinit();
    /* Let a receive callback that already read the queue handle finish. */
    vTaskDelay(pdMS_TO_TICKS(20U));
    q = s_rx_q;
    s_rx_q = NULL;
    if(q != NULL) vQueueDelete(q);
}

bool rd03d_link_is_running(void)
{
    return s_running;
}

bool rd03d_link_receive(rd03d_rx_t *out, uint32_t wait_ms)
{
    QueueHandle_t q = s_rx_q;
    if(out == NULL || q == NULL) return false;
    return xQueueReceive(q, out, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
}

bool rd03d_link_send_start(const uint8_t mac[6])
{
    return rd03d_send_text_(mac, "RADAR_START");
}

bool rd03d_link_send_stop(const uint8_t mac[6])
{
    return rd03d_send_text_(mac, "RADAR_STOP");
}

uint32_t rd03d_link_dropped(void)
{
    return s_dropped;
}
