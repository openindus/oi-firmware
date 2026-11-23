/**
 * @file Modem.cpp
 * @brief 4G modem (Telit LE910Q1-WW) over native USB: esp_modem + PPP netif
 * @author AFL
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#include "Modem.hpp"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "cxx_include/esp_modem_api.hpp"
#include "cxx_include/esp_modem_usb_api.hpp"
#include "esp_modem_config.h"
#include "esp_modem_usb_config.h"
#include "usb/usb_host.h"

using namespace esp_modem;

static const char* TAG = "Modem";

/* Power line */
#define MODEM_POWER_ON_PULSE_MS     500     // Short high pulse: power on only (no effect if already on)
#define MODEM_POWER_OFF_PULSE_MS    5000    // Long high pulse: power off
#define MODEM_AT_FAIL_MAX           30      // AT sync failures in a row (~1 s apart) before a power cycle
#define MODEM_USB_OFF_MS            10000   // Wait for the modem to leave USB after the power-off pulse

/* USB: Telit LE910Q1-WW */
#define MODEM_USB_VID               0x1BC7
#define MODEM_USB_PID               0x7020
#define MODEM_USB_INTF              2

#define MODEM_USB_PRESENT_MS        5000    // Modem already on: enumerated within this after USB Host install
#define MODEM_USB_BOOT_MS           30000   // After a power-on pulse: wait this long before another
#define MODEM_USB_POLL_MS           100

#define MODEM_DATA_RETRY_MS         5000
#define MODEM_GOT_IP_TIMEOUT_MS     60000
#define MODEM_REG_TIMEOUT_MS        120000
#define MODEM_REG_POLL_MS           2000

#define MODEM_APN_MAX_LEN           64

/* Event bits */
#define CONNECTED_BIT       BIT0
#define DISCONNECTED_BIT    BIT1
#define USB_GONE_BIT        BIT2
#define RUN_BIT             BIT3    // start() / stop()
#define WAKE_BIT            BIT4    // stop() or setApn(): leave the current wait

gpio_num_t Modem::_powerPin = GPIO_NUM_NC;

static EventGroupHandle_t _events = NULL;
static esp_netif_t *_netif = NULL;
static char _apn[MODEM_APN_MAX_LEN];
static bool _apnChanged = false;    // Under _apnLock
static portMUX_TYPE _apnLock = portMUX_INITIALIZER_UNLOCKED;
static volatile int _csq = 99;      // Last AT+CSQ <rssi> before data mode, 99 = unknown

/**
 * @brief Called by the USB DTE on terminal errors
 *
 * @param err Terminal error
 */
static void _onUsbError(terminal_error err)
{
    if (err == terminal_error::DEVICE_GONE) {
        ESP_LOGW(TAG, "USB modem disconnected");
        xEventGroupClearBits(_events, CONNECTED_BIT);
        xEventGroupSetBits(_events, USB_GONE_BIT);
    }
}

void Modem::setHwConfig(gpio_num_t powerPin)
{
    _powerPin = powerPin;
}

esp_err_t Modem::begin(const char *apn)
{
    esp_err_t err;

    if (_events != NULL) {
        ESP_LOGW(TAG, "Already started");
        return ESP_ERR_INVALID_STATE;
    }
    if (_powerPin == GPIO_NUM_NC) {
        ESP_LOGE(TAG, "Hardware not configured (modem only available on OI-Core)");
        return ESP_ERR_INVALID_STATE;
    }
    if (apn == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    setApn(apn);

    err = esp_netif_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) { // ESP_ERR_INVALID_STATE: already created
        ESP_LOGE(TAG, "Event loop creation failed: %s", esp_err_to_name(err));
        return err;
    }

    _events = xEventGroupCreate();
    if (_events == NULL) {
        return ESP_ERR_NO_MEM;
    }

    err = esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_GOT_IP, &_onIpEvent, NULL);
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_LOST_IP, &_onIpEvent, NULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Event handler registration failed: %s", esp_err_to_name(err));
        return err;
    }

    /* PPP netif: kept for the whole application lifetime, reused across USB reconnections */
    esp_netif_config_t netif_ppp_config = ESP_NETIF_DEFAULT_PPP();
    _netif = esp_netif_new(&netif_ppp_config);
    if (_netif == NULL) {
        ESP_LOGE(TAG, "PPP netif creation failed");
        return ESP_FAIL;
    }

    /* USB Host installed here (not by esp_modem): the task checks whether the modem is
     * enumerated before pulsing the power line, which would toggle a modem already on */
    usb_host_config_t host_config = {};
    host_config.intr_flags = ESP_INTR_FLAG_LOWMED;
    err = usb_host_install(&host_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "USB Host install failed: %s", esp_err_to_name(err));
        return err;
    }
    if (xTaskCreatePinnedToCore(_usbHostTask, "usb_host", 4096, NULL, 6, NULL, 0) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(_task, "modem", 6144, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void Modem::start(void)
{
    if (_events == NULL) {
        ESP_LOGE(TAG, "Modem is not initialized, call begin() first");
        return;
    }
    xEventGroupSetBits(_events, RUN_BIT);
}

void Modem::stop(void)
{
    if (_events == NULL) {
        ESP_LOGE(TAG, "Modem is not initialized, call begin() first");
        return;
    }
    xEventGroupClearBits(_events, RUN_BIT);
    xEventGroupSetBits(_events, WAKE_BIT);
}

void Modem::setApn(const char *apn)
{
    if (apn == NULL) {
        return;
    }
    taskENTER_CRITICAL(&_apnLock);
    strncpy(_apn, apn, sizeof(_apn) - 1);
    _apn[sizeof(_apn) - 1] = 0;
    _apnChanged = true;
    taskEXIT_CRITICAL(&_apnLock);
    if (_events != NULL) {
        xEventGroupSetBits(_events, WAKE_BIT);
    }
}

bool Modem::waitConnected(TickType_t timeout)
{
    if (_events == NULL) {
        return false;
    }
    return (xEventGroupWaitBits(_events, CONNECTED_BIT, pdFALSE, pdFALSE, timeout) & CONNECTED_BIT) != 0;
}

bool Modem::isConnected(void)
{
    return (_events != NULL) && (xEventGroupGetBits(_events) & CONNECTED_BIT);
}

bool Modem::getRssi(int *dbm)
{
    int csq = _csq;
    if (dbm == NULL || csq < 0 || csq > 31) {
        return false;
    }
    *dbm = -113 + 2 * csq;  // 3GPP TS 27.007: 0 = -113 dBm or less, 31 = -51 dBm or more
    return true;
}

esp_netif_t *Modem::getNetif(void)
{
    return _netif;
}

/**
 * @brief USB Host Lib events, as done by esp_modem when it installs the USB Host itself
 */
void Modem::_usbHostTask(void *arg)
{
    while (1) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

/**
 * @brief Whether a USB device (the modem is the only one on this port) is enumerated within timeout_ms
 */
static bool _usbPresent(uint32_t timeout_ms)
{
    for (uint32_t t = 0; t <= timeout_ms; t += MODEM_USB_POLL_MS) {
        uint8_t addrs[4];
        int num = 0;
        if (usb_host_device_addr_list_fill(sizeof(addrs), addrs, &num) == ESP_OK && num > 0) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(MODEM_USB_POLL_MS));
    }
    return false;
}

/**
 * @brief The power line drives the ON/OFF mosfet: high pulse (100 ms..1 s) = power on
 */
void Modem::_powerOn(void)
{
    ESP_LOGI(TAG, "Power on pulse (%d ms)", MODEM_POWER_ON_PULSE_MS);
    gpio_set_level(_powerPin, 1);
    vTaskDelay(pdMS_TO_TICKS(MODEM_POWER_ON_PULSE_MS));
    gpio_set_level(_powerPin, 0);
}

/**
 * @brief Long high pulse on the power line = power off
 */
void Modem::_powerOff(void)
{
    ESP_LOGW(TAG, "Power off pulse (%d ms)", MODEM_POWER_OFF_PULSE_MS);
    gpio_set_level(_powerPin, 1);
    vTaskDelay(pdMS_TO_TICKS(MODEM_POWER_OFF_PULSE_MS));
    gpio_set_level(_powerPin, 0);
}

void Modem::_onIpEvent(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == IP_EVENT_PPP_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        esp_netif_dns_info_t dns;
        ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "Gateway: " IPSTR, IP2STR(&event->ip_info.gw));
        if (esp_netif_get_dns_info(event->esp_netif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
            ESP_LOGI(TAG, "DNS: " IPSTR, IP2STR(&dns.ip.u_addr.ip4));
        }
        xEventGroupClearBits(_events, DISCONNECTED_BIT);
        xEventGroupSetBits(_events, CONNECTED_BIT);
    } else if (id == IP_EVENT_PPP_LOST_IP) {
        ESP_LOGW(TAG, "Lost IP");
        xEventGroupClearBits(_events, CONNECTED_BIT);
        xEventGroupSetBits(_events, DISCONNECTED_BIT);
    }
}

static const char *_resultStr(command_result res)
{
    switch (res) {
    case command_result::OK:      return "OK";
    case command_result::FAIL:    return "FAIL";
    case command_result::TIMEOUT: return "TIMEOUT";
    default:                      return "?";
    }
}

/**
 * @brief Send an AT command and log the full raw response
 */
static void _logAt(DCE *dce, const char *cmd)
{
    std::string out;
    std::string at = std::string(cmd) + "\r";
    command_result res = dce->at_raw(at, out, "OK", "ERROR", 3000);
    for (auto &c : out) {
        if (c == '\r' || c == '\n') {
            c = ' ';
        }
    }
    ESP_LOGI(TAG, "%s -> [%s] %s", cmd, _resultStr(res), out.c_str());
}

/**
 * @brief Return the <stat> field of +CEREG (1 = home, 5 = roaming, 2 = searching, 3 = denied), -1 on error
 */
static int _getCereg(DCE *dce)
{
    std::string out;
    if (dce->at_raw("AT+CEREG?\r", out, "OK", "ERROR", 3000) != command_result::OK) {
        return -1;
    }
    size_t pos = out.find("+CEREG:");
    if (pos == std::string::npos) {
        return -1;
    }
    pos = out.find(',', pos);
    if (pos == std::string::npos) {
        return -1;
    }
    return atoi(out.c_str() + pos + 1);
}

/**
 * @brief Set the APN, remove other PDP contexts and force a new LTE attach
 */
static void _configureNetwork(DCE *dce)
{
    char apn[sizeof(_apn)];
    taskENTER_CRITICAL(&_apnLock);
    memcpy(apn, _apn, sizeof(apn));
    _apnChanged = false;
    taskEXIT_CRITICAL(&_apnLock);

    PdpContext pdp(apn);
    ESP_LOGI(TAG, "AT+CGDCONT=1,\"IP\",\"%s\" -> %s", apn, _resultStr(dce->set_pdp_context(pdp)));
    _logAt(dce, "AT+CGDCONT=2"); // Undefine context 2 (may be auto-provisioned by the operator)

    /* Radio off/on: the modem retries the attach with the new APN */
    _logAt(dce, "AT+CFUN=4");
    vTaskDelay(pdMS_TO_TICKS(2000));
    _logAt(dce, "AT+CFUN=1");
}

/**
 * @brief Poll +CEREG until registered (home or roaming), timeout, USB gone, stop() or setApn()
 */
static bool _waitRegistered(DCE *dce, uint32_t timeout_ms)
{
    int last = -2;
    for (uint32_t t = 0; t < timeout_ms; t += MODEM_REG_POLL_MS) {
        if (xEventGroupGetBits(_events) & (USB_GONE_BIT | WAKE_BIT)) {
            return false;
        }
        int stat = _getCereg(dce);
        if (stat != last) {
            ESP_LOGI(TAG, "CEREG stat = %d", stat);
            last = stat;
        }
        if (stat == 1 || stat == 5) {
            return true;
        }
        xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(MODEM_REG_POLL_MS));
    }
    return false;
}

/**
 * @brief Connection task: USB presence and power, AT setup, registration, PPP, reconnection
 */
void Modem::_task(void *arg)
{
    struct esp_modem_usb_term_config usb_config = ESP_MODEM_DEFAULT_USB_CONFIG(MODEM_USB_VID, MODEM_USB_PID, MODEM_USB_INTF);
    usb_config.install_usb_host = false;    // Done by begin()
    const esp_modem_dte_config_t dte_config = ESP_MODEM_DTE_DEFAULT_USB_CONFIG(usb_config);
    esp_modem_dce_config_t dce_config = ESP_MODEM_DCE_DEFAULT_CONFIG(_apn);

    while (1) {
        xEventGroupClearBits(_events, CONNECTED_BIT | DISCONNECTED_BIT | USB_GONE_BIT);

        /* Power-on pulse only if the modem is not on USB (off, or gone and not back).
         * create_usb_dte() can't be given a timeout: without C++ exceptions it aborts. */
        if (!_usbPresent(MODEM_USB_PRESENT_MS)) {
            ESP_LOGW(TAG, "Modem not on USB after %d ms", MODEM_USB_PRESENT_MS);
            _powerOn();
            if (!_usbPresent(MODEM_USB_BOOT_MS)) {
                ESP_LOGW(TAG, "Modem still not on USB %d ms after the pulse", MODEM_USB_BOOT_MS);
                continue;
            }
        }

        /* Blocks until the modem enumerates on USB (timeout_ms = 0: wait forever) */
        ESP_LOGI(TAG, "Waiting for USB modem (VID 0x%04X, PID 0x%04X, intf %d)...",
                 MODEM_USB_VID, MODEM_USB_PID, MODEM_USB_INTF);
        std::shared_ptr<DTE> dte = create_usb_dte(&dte_config);
        if (dte == nullptr) {
            ESP_LOGE(TAG, "Failed to create USB DTE");
            vTaskDelay(pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
            continue;
        }
        dte->set_error_cb(_onUsbError);

        std::unique_ptr<DCE> dce = create_generic_dce(&dce_config, dte, _netif);
        if (dce == nullptr) {
            ESP_LOGE(TAG, "Failed to create DCE");
            vTaskDelay(pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
            continue;
        }
        ESP_LOGI(TAG, "USB modem connected");

        /* The modem may still be in data mode (ex: ESP reset without modem power cycle) */
        if (dce->set_mode(modem_mode::AUTODETECT) && dce->get_mode() == modem_mode::DATA_MODE) {
            dce->set_mode(modem_mode::COMMAND_MODE);
        }

        bool radioOn = true;    // CFUN=1 at modem power-on: turned off below if not started
        int atFails = 0;
        bool ledSet = false;

        while (!(xEventGroupGetBits(_events) & USB_GONE_BIT)) {

            if (dce->sync() != command_result::OK) {
                if (++atFails >= MODEM_AT_FAIL_MAX) {
                    /* On USB but stuck: power cycle. Once it has left USB, the outer
                     * loop sees it absent and sends the power-on pulse. */
                    ESP_LOGW(TAG, "No AT response %d times: power cycle", atFails);
                    _powerOff();
                    xEventGroupWaitBits(_events, USB_GONE_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(MODEM_USB_OFF_MS));
                    break;
                }
                ESP_LOGW(TAG, "No AT response, retrying");
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            atFails = 0;

            /* Status LED: GPIO1 in alternate function, then LED mode 12 (once per USB connection) */
            if (!ledSet) {
                _logAt(dce.get(), "AT#GPIO=1,0,2");
                _logAt(dce.get(), "AT#SLED=12");
                ledSet = true;
            }

            /* Stopped: radio off, wait for start() */
            if (!(xEventGroupGetBits(_events) & RUN_BIT)) {
                if (radioOn) {
                    _logAt(dce.get(), "AT+CFUN=4");
                    radioOn = false;
                }
                xEventGroupWaitBits(_events, RUN_BIT | USB_GONE_BIT, pdFALSE, pdFALSE, portMAX_DELAY);
                continue;
            }
            xEventGroupClearBits(_events, WAKE_BIT);

            taskENTER_CRITICAL(&_apnLock);
            bool apnChanged = _apnChanged;
            taskEXIT_CRITICAL(&_apnLock);
            int stat = _getCereg(dce.get());
            if (apnChanged || !radioOn || (stat != 1 && stat != 5)) {
                _configureNetwork(dce.get());   // Ends with AT+CFUN=1
                radioOn = true;
            }

            ESP_LOGI(TAG, "Waiting for network registration...");
            if (!_waitRegistered(dce.get(), MODEM_REG_TIMEOUT_MS)) {
                if (xEventGroupGetBits(_events) & (USB_GONE_BIT | WAKE_BIT)) {
                    continue;
                }
                ESP_LOGW(TAG, "Not registered after %d ms", MODEM_REG_TIMEOUT_MS);
                _logAt(dce.get(), "AT+CEER"); // Extended error report of the last failure
                continue;
            }

            int rssi = 99, ber = 99;
            dce->get_signal_quality(rssi, ber);
            _csq = rssi;    // No AT command in data mode (no CMUX): kept for the session
            std::string op;
            int act = -1;
            dce->get_operator_name(op, act);
            ESP_LOGI(TAG, "Registered | Signal: rssi=%d ber=%d | Operator: '%s' (AcT %d)", rssi, ber, op.c_str(), act);

            xEventGroupClearBits(_events, CONNECTED_BIT | DISCONNECTED_BIT);
            if (!dce->set_mode(modem_mode::DATA_MODE)) {
                ESP_LOGW(TAG, "Data mode failed, retry in %d ms", MODEM_DATA_RETRY_MS);
                _logAt(dce.get(), "AT+CEER");
                xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
                continue;
            }

            ESP_LOGI(TAG, "Data mode, waiting for IP...");
            EventBits_t bits = xEventGroupWaitBits(_events, CONNECTED_BIT | USB_GONE_BIT | WAKE_BIT, pdFALSE,
                                                   pdFALSE, pdMS_TO_TICKS(MODEM_GOT_IP_TIMEOUT_MS));
            if (bits & USB_GONE_BIT) {
                break;
            }
            if ((bits & CONNECTED_BIT) && !(bits & WAKE_BIT)) {
                /* Connected: stay here until the link is lost, stop() or setApn() */
                bits = xEventGroupWaitBits(_events, DISCONNECTED_BIT | USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                           portMAX_DELAY);
                if (bits & USB_GONE_BIT) {
                    break;
                }
            } else if (!(bits & WAKE_BIT)) {
                ESP_LOGW(TAG, "No IP after %d ms", MODEM_GOT_IP_TIMEOUT_MS);
            }

            /* Back to command mode then retry (at once after stop() or setApn()) */
            dce->set_mode(modem_mode::COMMAND_MODE);
            if (!(xEventGroupGetBits(_events) & WAKE_BIT)) {
                xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
            }
        }

        ESP_LOGW(TAG, "Destroying DCE, waiting for USB reconnection");
        dce.reset();
        dte.reset();
    }
}
