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

/**
 * @brief Modem status, from power-up to connection. Errors are also logged (ESP_LOGE).
 */
enum class ModemStatus {
    OFF,                // Not started (begin() not called, or stop())
    NO_MODEM,           // Modem not detected on USB (power?)
    SIM_NOT_INSERTED,   // No SIM card
    SIM_PIN_REQUIRED,   // The SIM needs a PIN: call setPin()
    SIM_PIN_WRONG,      // The PIN given by setPin() was refused (not retried until a new setPin())
    SIM_PUK_REQUIRED,   // SIM blocked after too many wrong PINs: unlock it in a phone (PUK)
    SIM_ERROR,          // Other SIM error (see logs)
    SEARCHING,          // SIM ready, searching for a network
    DENIED,             // Network found but registration denied by the operator (see logs for the cause)
    NOT_REGISTERED,     // No network registration within the timeout (coverage? antenna?), retried
    REGISTERED,         // Registered, opening the data connection (PPP)
    CONNECTED,          // PPP up, IP address obtained
};

class Modem
{
public:

    friend class Core;

    /**
     * @brief Install the USB Host and start the connection task, radio off (AT+CFUN=4)
     * until start(). The PPP netif is created immediately. The task pulses the power-on
     * line only if the modem is not enumerated on USB.
     *
     * @param apn Access Point Name (ex: "iot.1nce.net"), up to 63 chars. NULL or "" (default):
     * automatic, the PDP context is set with an empty APN and the network provides the
     * default APN of the subscription at attach.
     * @return ESP_OK on success
     */
    static esp_err_t begin(const char *apn = NULL);

    /**
     * @brief Stop the connection task (PPP closed, radio off: the modem stays powered),
     * uninstall the USB Host and free the resources. begin() can be called again.
     * The APN and PIN are kept.
     *
     * @return ESP_OK on success, ESP_ERR_TIMEOUT if the task did not stop (resources kept)
     */
    static esp_err_t end(void);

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
     * @param apn Access Point Name, up to 63 chars. NULL or "": automatic (see begin())
     */
    static void setApn(const char *apn);

    /**
     * @brief Set the SIM PIN, used only if the SIM asks for it. Can be called before or after
     * begin(). A refused PIN is never retried (the SIM blocks after 3 wrong PINs): call setPin()
     * again with the right one.
     *
     * @param pin 4 to 8 digits, NULL to clear
     */
    static void setPin(const char *pin);

    /**
     * @brief Current status (SIM, registration, connection)
     */
    static ModemStatus getStatus(void);

    /**
     * @brief Status as a readable string
     */
    static const char *statusToString(ModemStatus status);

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

    static esp_err_t _teardown(void);
    static void _task(void *arg);
    static void _usbHostTask(void *arg);
    static void _onIpEvent(void *arg, esp_event_base_t base, int32_t id, void *data);
    static void _powerOn(void);
    static void _powerOff(void);
};
