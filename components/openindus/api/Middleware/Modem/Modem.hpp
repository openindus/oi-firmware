/**
 * @file Modem.hpp
 * @brief 4G modem (Telit LE910Q1-WW) over native USB: esp_modem + PPP netif
 * @author AFL
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#pragma once

#include "esp_err.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"

class Modem
{
public:

    friend class Core;

    /**
     * @brief Install the USB Host and start the connection task, radio off (AT+CFUN=4)
     * until start(). The PPP netif is created immediately. The task pulses the power-on
     * line only if the modem is not enumerated on USB.
     *
     * @param apn Access Point Name (ex: "iot.1nce.net"), up to 63 chars
     * @return ESP_OK on success
     */
    static esp_err_t begin(const char *apn);

    /**
     * @brief Radio on: registration then PPP, retried until stop(). The IP is
     * obtained asynchronously (IP_EVENT_PPP_GOT_IP).
     */
    static void start(void);

    /**
     * @brief Leave data mode (PPP closed) and radio off (AT+CFUN=4). The modem stays
     * powered and enumerated on USB.
     */
    static void stop(void);

    /**
     * @brief Change the APN. Applied at once if started (PPP closed, new attach),
     * else at the next start().
     *
     * @param apn Access Point Name, up to 63 chars
     */
    static void setApn(const char *apn);

    /**
     * @brief Wait until the PPP netif got an IP address
     *
     * @param timeout Max time to wait (portMAX_DELAY for infinite)
     * @return true if connected
     */
    static bool waitConnected(TickType_t timeout);

    /**
     * @brief Whether the PPP netif has an IP address
     */
    static bool isConnected(void);

    /**
     * @brief Signal read (AT+CSQ) just before the last switch to data mode: no AT
     * command can be sent during PPP (no CMUX), so it stays fixed for the session.
     *
     * @param dbm Set only if known
     * @return true if known
     */
    static bool getRssi(int *dbm);

    /**
     * @brief PPP netif handle (valid after begin())
     */
    static esp_netif_t *getNetif(void);

protected:

    /**
     * @brief Set the ON/OFF line of the modem. The GPIO must already be configured
     * as an output, low (done by Core::init()).
     *
     * @param powerPin GPIO driving the ON/OFF mosfet
     */
    static void setHwConfig(gpio_num_t powerPin);

private:

    static gpio_num_t _powerPin;

    static void _task(void *arg);
    static void _usbHostTask(void *arg);
    static void _onIpEvent(void *arg, esp_event_base_t base, int32_t id, void *data);
    static void _powerOn(void);
    static void _powerOff(void);
};
