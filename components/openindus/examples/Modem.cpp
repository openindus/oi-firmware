/**
 * @file Modem.cpp
 * @brief Modem example: 4G connection (PPP), signal level and HTTP GET through the modem netif
 * @author AFL
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#include "OpenIndus.h"
#include "Arduino.h"
#include "esp_http_client.h"
#include "net/if.h"

static const char* TAG = "main";

#define HTTP_URL            "http://httpbin.org/get"
#define HTTP_BUFFER_SIZE    512

Core core;

/**
 * @brief Simple HTTP GET bound to the modem PPP netif (not the default interface)
 */
static void httpGet(void)
{
    /* Interface name of the PPP netif (ex: "pp1"), used to bind the socket */
    struct ifreq ifr = {};
    if (esp_netif_get_netif_impl_name(core.modem.getNetif(), ifr.ifr_name) != ESP_OK) {
        ESP_LOGE(TAG, "Cannot get the modem interface name");
        return;
    }

    esp_http_client_config_t config = {};
    config.url = HTTP_URL;
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = 10000;
    config.if_name = &ifr;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "HTTP client init failed");
        return;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP open failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return;
    }

    int64_t length = esp_http_client_fetch_headers(client);
    ESP_LOGI(TAG, "GET %s via %s -> status %d, length %lld", HTTP_URL, ifr.ifr_name,
             esp_http_client_get_status_code(client), length);

    static char buffer[HTTP_BUFFER_SIZE + 1];
    int read;
    while ((read = esp_http_client_read(client, buffer, HTTP_BUFFER_SIZE)) > 0) {
        buffer[read] = '\0';
        ESP_LOGI(TAG, "%s", buffer);
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
}

void setup(void)
{
    /* Power on the modem (radio off), then radio on: SIM, registration and PPP in background */
    // core.modem.setPin("1234"); // Only if the SIM card has a PIN code
    if (core.modem.begin() != ESP_OK) { // Automatic APN, or begin("iot.1nce.net") with the APN of your SIM provider
        ESP_LOGE(TAG, "Modem init failed");
        return;
    }
    core.modem.start();
}

void loop(void)
{
    /* The connection may take several minutes (network search, other networks tried if denied...):
     * waited here, without blocking setup(). One HTTP GET at each new connection. */
    static bool wasConnected = false;
    bool connected = core.modem.waitConnected(pdMS_TO_TICKS(60000));

    if (connected && !wasConnected) {
        int dbm;
        ESP_LOGI(TAG, "Connected to the 4G network");
        if (core.modem.getRssi(&dbm)) {
            ESP_LOGI(TAG, "Signal: %d dBm", dbm);
        }
        httpGet();
    } else if (!connected) {
        ESP_LOGW(TAG, "Not connected yet (%s), the modem keeps retrying",
                 Modem::statusToString(core.modem.getStatus()));
    }
    wasConnected = connected;
    delay(1000);
}
