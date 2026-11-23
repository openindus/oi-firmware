/**
 * @file Modem.cpp
 * @brief Modem example: 4G connection (PPP) and signal level
 * @author AFL
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#include "OpenIndus.h"
#include "Arduino.h"

static const char* TAG = "main";

Core core;

void setup(void)
{
    /* Power on the modem (radio off), then radio on: registration and PPP in background */
    if (core.modem.begin("iot.1nce.net") != ESP_OK) { // APN of your SIM provider
        ESP_LOGE(TAG, "Modem init failed");
        return;
    }
    core.modem.start();

    if (core.modem.waitConnected(pdMS_TO_TICKS(180000))) {
        int dbm;
        ESP_LOGI(TAG, "Connected to the 4G network");
        if (core.modem.getRssi(&dbm)) {
            ESP_LOGI(TAG, "Signal: %d dBm", dbm);
        }
    } else {
        ESP_LOGW(TAG, "Not connected yet, the modem keeps retrying");
    }
}

void loop(void)
{
    delay(1000);
}
