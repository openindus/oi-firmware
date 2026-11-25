/**
 * @file Modem.cpp
 * @brief 4G modem (Telit LE910Q1-WW) over native USB: esp_modem + PPP netif
 * @author AFL
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

/* Debug logs (AT commands and responses) compiled in whatever CONFIG_LOG_MAXIMUM_LEVEL,
 * shown only after esp_log_level_set("Modem", ESP_LOG_DEBUG) */
#define LOG_LOCAL_LEVEL ESP_LOG_DEBUG

#include "Modem.hpp"

#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <vector>
#include "esp_log.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "cxx_include/esp_modem_api.hpp"
#include "cxx_include/esp_modem_usb_api.hpp"
#include "esp_modem_config.h"
#include "esp_modem_usb_config.h"
#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"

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

/* Tasks. The CDC-ACM driver task must preempt the modem task, on the same core: cdc_acm_host_close()
 * (DTE destroyed) flushes the IN endpoints then releases the interfaces at once, which fails and aborts
 * (ESP_ERROR_CHECK, ESP_ERR_INVALID_STATE) if the driver task has not yet handled the flushed transfers. */
#define MODEM_TASK_CORE             0
#define MODEM_TASK_PRIO             5
#define MODEM_CDC_TASK_PRIO         (MODEM_TASK_PRIO + 1)
#define MODEM_USB_TASK_PRIO         (MODEM_TASK_PRIO + 1)

#define MODEM_USB_PRESENT_MS        5000    // Modem already on: enumerated within this after USB Host install
#define MODEM_USB_BOOT_MS           30000   // After a power-on pulse: wait this long before another
#define MODEM_USB_POLL_MS           100

#define MODEM_AT_TIMEOUT_MS         3000
#define MODEM_PIN_TIMEOUT_MS        10000
#define MODEM_SIM_RETRY_MS          10000   // SIM not ready (no SIM, PIN...): checked again after this
#define MODEM_SIM_READY_MS          10000   // After a PIN: wait this long for +CPIN: READY
#define MODEM_DATA_RETRY_MS         5000    // Connection lost: new attempt after this
#define MODEM_GOT_IP_TIMEOUT_MS     60000
#define MODEM_REG_TIMEOUT_MS        120000
#define MODEM_REG_POLL_MS           2000
#define MODEM_COPS_TIMEOUT_MS       180000  // AT+COPS=? scan, AT+COPS=0/1 (answer after the registration attempt)
#define MODEM_BACKOFF_MIN_MS        30000   // Failed attempt: radio off this long, doubled each time...
#define MODEM_BACKOFF_MAX_MS        900000  // ...up to this. Reset by a connection, setApn() or setPin()
#define MODEM_END_TIMEOUT_MS        60000   // end(): max time for the task to stop (PPP close can take 30 s)
#define MODEM_USB_END_TIMEOUT_MS    5000

#define MODEM_APN_MAX_LEN           64
#define MODEM_PIN_MAX_LEN           9       // 8 digits + '\0'

/* Event bits */
#define CONNECTED_BIT       BIT0
#define DISCONNECTED_BIT    BIT1
#define USB_GONE_BIT        BIT2
#define RUN_BIT             BIT3    // start() / stop()
#define WAKE_BIT            BIT4    // stop(), setApn() or setPin(): leave the current wait
#define QUIT_BIT            BIT5    // end(): the task stops
#define TASK_DONE_BIT       BIT6    // The connection task has stopped
#define USB_TASK_DONE_BIT   BIT7    // The USB Host task has stopped

/* +CEREG <stat> (3GPP TS 27.007) */
#define CEREG_NOT_SEARCHING 0
#define CEREG_HOME          1
#define CEREG_SEARCHING     2
#define CEREG_DENIED        3
#define CEREG_UNKNOWN       4
#define CEREG_ROAMING       5

gpio_num_t Modem::_powerPin = GPIO_NUM_NC;

static EventGroupHandle_t _events = NULL;
static esp_netif_t *_netif = NULL;
static TaskHandle_t _taskHandle = NULL;
static TaskHandle_t _usbTaskHandle = NULL;
static bool _usbInstalled = false;
static bool _handlersRegistered = false;
static volatile bool _usbQuit = false;
static portMUX_TYPE _statusLock = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE _cfgLock = portMUX_INITIALIZER_UNLOCKED;
static char _apn[MODEM_APN_MAX_LEN];    // Under _cfgLock
static bool _apnChanged = false;        // Under _cfgLock
static char _pin[MODEM_PIN_MAX_LEN];    // Under _cfgLock, "" = none
static bool _pinNew = false;            // Under _cfgLock: _pin not tried yet
static volatile int _csq = 99;          // Last AT+CSQ <rssi> before data mode, 99 = unknown
static ModemStatus _status = ModemStatus::OFF;  // Under _statusLock (modem task and IP event handler)

/**
 * @brief Update the status
 * @return true if it changed (to log a state only once)
 */
static bool _setStatus(ModemStatus status)
{
    taskENTER_CRITICAL(&_statusLock);
    bool changed = (_status != status);
    _status = status;
    taskEXIT_CRITICAL(&_statusLock);
    return changed;
}

/**
 * @brief Called by the USB DTE on terminal errors
 *
 * @param err Terminal error
 */
static void _onUsbError(terminal_error err)
{
    if (err == terminal_error::DEVICE_GONE) {
        ESP_LOGW(TAG, "Modem disconnected from USB");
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

    /* Any failure below: what was done is undone, begin() can be called again */
    _handlersRegistered = true;
    err = esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_GOT_IP, &_onIpEvent, NULL);
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_LOST_IP, &_onIpEvent, NULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Event handler registration failed: %s", esp_err_to_name(err));
        _teardown();
        return err;
    }

    /* PPP netif: kept until end(), reused across USB reconnections */
    esp_netif_config_t netif_ppp_config = ESP_NETIF_DEFAULT_PPP();
    _netif = esp_netif_new(&netif_ppp_config);
    if (_netif == NULL) {
        ESP_LOGE(TAG, "PPP netif creation failed");
        _teardown();
        return ESP_FAIL;
    }

    /* USB Host installed here (not by esp_modem): the task checks whether the modem is
     * enumerated before pulsing the power line, which would toggle a modem already on */
    usb_host_config_t host_config = {};
    host_config.intr_flags = ESP_INTR_FLAG_LOWMED;
    err = usb_host_install(&host_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "USB Host install failed: %s", esp_err_to_name(err));
        _teardown();
        return err;
    }
    _usbInstalled = true;
    _usbQuit = false;
    if (xTaskCreatePinnedToCore(_usbHostTask, "usb_host", 4096, NULL, MODEM_USB_TASK_PRIO, &_usbTaskHandle,
                                MODEM_TASK_CORE) != pdPASS) {
        _usbTaskHandle = NULL;
        _teardown();
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreatePinnedToCore(_task, "modem", 6144, NULL, MODEM_TASK_PRIO, &_taskHandle, MODEM_TASK_CORE) != pdPASS) {
        _taskHandle = NULL;
        _teardown();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t Modem::end(void)
{
    if (_events == NULL) {
        ESP_LOGW(TAG, "Not started");
        return ESP_ERR_INVALID_STATE;
    }
    return _teardown();
}

/**
 * @brief Undo begin(), step by step (also used when begin() fails half-way)
 */
esp_err_t Modem::_teardown(void)
{
    esp_err_t err;

    /* Connection task: closes PPP, radio off, destroys the DCE/DTE (USB device closed) */
    if (_taskHandle != NULL) {
        xEventGroupClearBits(_events, RUN_BIT);
        xEventGroupSetBits(_events, QUIT_BIT | WAKE_BIT);
        if (!(xEventGroupWaitBits(_events, TASK_DONE_BIT, pdFALSE, pdFALSE,
                                  pdMS_TO_TICKS(MODEM_END_TIMEOUT_MS)) & TASK_DONE_BIT)) {
            ESP_LOGE(TAG, "The modem task did not stop within %d s", MODEM_END_TIMEOUT_MS / 1000);
            return ESP_ERR_TIMEOUT;
        }
        _taskHandle = NULL;
    }

    /* Root port off while the USB Host task still runs, so that the modem's disconnection is handled
     * now. Otherwise usb_host_uninstall() powers the port off itself with the modem still attached, and the
     * disconnection interrupt arrives once the library is half uninstalled (crash in proc_req_callback()).
     * Done before the CDC-ACM uninstall: the device must still be known when its disconnection is handled.
     * Only the USB link is cut, the modem stays powered. */
    if (_usbTaskHandle != NULL && usb_host_lib_set_root_port_power(false) == ESP_OK) {
        for (uint32_t t = 0; t < MODEM_USB_END_TIMEOUT_MS; t += MODEM_USB_POLL_MS) {
            uint8_t addrs[4];
            int num = 0;
            if (usb_host_device_addr_list_fill(sizeof(addrs), addrs, &num) != ESP_OK || num == 0) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(MODEM_USB_POLL_MS));
        }
    }

    /* CDC-ACM driver: installed by esp_modem with the first DTE, never removed by it */
    if (_usbInstalled) {
        err = cdc_acm_host_uninstall();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) { // ESP_ERR_INVALID_STATE: not installed
            ESP_LOGW(TAG, "CDC-ACM driver uninstall failed: %s", esp_err_to_name(err));
        }
    }

    /* USB Host task: frees the devices then stops */
    if (_usbTaskHandle != NULL) {
        _usbQuit = true;
        usb_host_lib_unblock();
        if (!(xEventGroupWaitBits(_events, USB_TASK_DONE_BIT, pdFALSE, pdFALSE,
                                  pdMS_TO_TICKS(MODEM_USB_END_TIMEOUT_MS)) & USB_TASK_DONE_BIT)) {
            ESP_LOGE(TAG, "The USB Host task did not stop within %d s", MODEM_USB_END_TIMEOUT_MS / 1000);
            return ESP_ERR_TIMEOUT;
        }
        _usbTaskHandle = NULL;
    }
    if (_usbInstalled) {
        err = usb_host_uninstall();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "USB Host uninstall failed: %s", esp_err_to_name(err));
        }
        _usbInstalled = false;
    }

    if (_handlersRegistered) {
        esp_event_handler_unregister(IP_EVENT, IP_EVENT_PPP_GOT_IP, &_onIpEvent);
        esp_event_handler_unregister(IP_EVENT, IP_EVENT_PPP_LOST_IP, &_onIpEvent);
        _handlersRegistered = false;
    }
    if (_netif != NULL) {
        esp_netif_destroy(_netif);
        _netif = NULL;
    }
    vEventGroupDelete(_events);
    _events = NULL;
    _csq = 99;
    _setStatus(ModemStatus::OFF);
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
        apn = ""; // Automatic: empty APN, provided by the network
    }
    taskENTER_CRITICAL(&_cfgLock);
    strncpy(_apn, apn, sizeof(_apn) - 1);
    _apn[sizeof(_apn) - 1] = 0;
    _apnChanged = true;
    taskEXIT_CRITICAL(&_cfgLock);
    if (_events != NULL) {
        xEventGroupSetBits(_events, WAKE_BIT);
    }
}

void Modem::setPin(const char *pin)
{
    if (pin == NULL) {
        pin = "";
    }
    size_t len = strlen(pin);
    if (len != 0 && (len < 4 || len > 8)) {
        ESP_LOGE(TAG, "Invalid SIM PIN: 4 to 8 digits expected");
        return;
    }
    for (size_t i = 0; i < len; i++) {
        if (!isdigit((unsigned char)pin[i])) {
            ESP_LOGE(TAG, "Invalid SIM PIN: 4 to 8 digits expected");
            return;
        }
    }
    taskENTER_CRITICAL(&_cfgLock);
    strcpy(_pin, pin);
    _pinNew = (len != 0);
    taskEXIT_CRITICAL(&_cfgLock);
    if (_events != NULL) {
        xEventGroupSetBits(_events, WAKE_BIT);
    }
}

ModemStatus Modem::getStatus(void)
{
    taskENTER_CRITICAL(&_statusLock);
    ModemStatus status = _status;
    taskEXIT_CRITICAL(&_statusLock);
    return status;
}

const char *Modem::statusToString(ModemStatus status)
{
    switch (status) {
    case ModemStatus::OFF:              return "off";
    case ModemStatus::NO_MODEM:         return "modem not detected on USB";
    case ModemStatus::SIM_NOT_INSERTED: return "no SIM card";
    case ModemStatus::SIM_PIN_REQUIRED: return "SIM PIN required";
    case ModemStatus::SIM_PIN_WRONG:    return "wrong SIM PIN";
    case ModemStatus::SIM_PUK_REQUIRED: return "SIM blocked (PUK required)";
    case ModemStatus::SIM_ERROR:        return "SIM error";
    case ModemStatus::SEARCHING:        return "searching for a network";
    case ModemStatus::DENIED:           return "registration denied by the operator";
    case ModemStatus::NOT_REGISTERED:   return "not registered";
    case ModemStatus::REGISTERED:       return "registered";
    case ModemStatus::CONNECTED:        return "connected";
    default:                            return "?";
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
    while (!_usbQuit) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);  // Unblocked by end()
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }

    /* end(): free the devices (if the root port could not be powered off) and handle the pending events
     * (port recovery after the disconnection...) so that usb_host_uninstall() succeeds */
    usb_host_device_free_all();
    for (int i = 0; i < 20; i++) {
        uint32_t flags = 0;
        if (usb_host_lib_handle_events(pdMS_TO_TICKS(100), &flags) == ESP_ERR_TIMEOUT) {
            break;  // Nothing left to handle
        }
    }
    xEventGroupSetBits(_events, USB_TASK_DONE_BIT);
    vTaskDelete(NULL);
}

static bool _quitting(void)
{
    return (xEventGroupGetBits(_events) & QUIT_BIT) != 0;
}

/**
 * @brief Whether a USB device (the modem is the only one on this port) is enumerated within timeout_ms
 */
static bool _usbPresent(uint32_t timeout_ms)
{
    for (uint32_t t = 0; t <= timeout_ms && !_quitting(); t += MODEM_USB_POLL_MS) {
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
    ESP_LOGD(TAG, "Power on pulse (%d ms)", MODEM_POWER_ON_PULSE_MS);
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
        ESP_LOGI(TAG, "Connected, IP: " IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGD(TAG, "Gateway: " IPSTR, IP2STR(&event->ip_info.gw));
        if (esp_netif_get_dns_info(event->esp_netif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
            ESP_LOGD(TAG, "DNS: " IPSTR, IP2STR(&dns.ip.u_addr.ip4));
        }
        _setStatus(ModemStatus::CONNECTED);
        xEventGroupClearBits(_events, DISCONNECTED_BIT);
        xEventGroupSetBits(_events, CONNECTED_BIT);
    } else if (id == IP_EVENT_PPP_LOST_IP) {
        ESP_LOGW(TAG, "Connection lost");
        _setStatus(ModemStatus::REGISTERED);
        xEventGroupClearBits(_events, CONNECTED_BIT);
        xEventGroupSetBits(_events, DISCONNECTED_BIT);
    }
}

/*******************************************************************************
 * AT helpers
 ******************************************************************************/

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
 * @brief Response on one line (CR/LF replaced by spaces, trimmed)
 */
static std::string _oneLine(const std::string &in)
{
    std::string out;
    for (char c : in) {
        if (c == '\r' || c == '\n') {
            c = ' ';
        }
        if (c == ' ' && (out.empty() || out.back() == ' ')) {
            continue;
        }
        out += c;
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

/**
 * @brief Text after "<prefix>" up to the end of the line, trimmed ("" if not found)
 */
static std::string _field(const std::string &in, const char *prefix)
{
    size_t pos = in.find(prefix);
    if (pos == std::string::npos) {
        return "";
    }
    pos += strlen(prefix);
    size_t end = in.find_first_of("\r\n", pos);
    std::string out = in.substr(pos, (end == std::string::npos) ? std::string::npos : end - pos);
    while (!out.empty() && out.front() == ' ') {
        out.erase(0, 1);
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

/**
 * @brief Error text of a failed AT command (verbose with AT+CMEE=2)
 */
static std::string _errorText(command_result res, const std::string &out)
{
    if (res == command_result::TIMEOUT) {
        return "no response";
    }
    std::string err = _field(out, "+CME ERROR:");
    if (err.empty()) {
        err = _field(out, "+CMS ERROR:");
    }
    return err.empty() ? "ERROR" : err;
}

/**
 * @brief Send an AT command, response in out (logged at debug level)
 */
static command_result _at(DCE *dce, const char *cmd, std::string &out, uint32_t timeout_ms = MODEM_AT_TIMEOUT_MS)
{
    out.clear();
    command_result res = dce->at_raw(std::string(cmd) + "\r", out, "OK", "ERROR", timeout_ms);
    ESP_LOGD(TAG, "%s -> [%s] %s", cmd, _resultStr(res), _oneLine(out).c_str());
    return res;
}

/**
 * @brief Send an AT command, log a warning if it fails
 */
static bool _atCheck(DCE *dce, const char *cmd)
{
    std::string out;
    command_result res = _at(dce, cmd, out);
    if (res != command_result::OK) {
        ESP_LOGW(TAG, "%s failed: %s", cmd, _errorText(res, out).c_str());
        return false;
    }
    return true;
}

/**
 * @brief Extended error report of the last failure (AT+CEER), "" if none
 */
static std::string _getCeer(DCE *dce)
{
    std::string out;
    if (_at(dce, "AT+CEER", out) != command_result::OK) {
        return "";
    }
    return _field(out, "+CEER:");
}

/**
 * @brief Signal level as text, for error messages
 */
static std::string _signalText(DCE *dce)
{
    int rssi = 99, ber = 99;
    if (dce->get_signal_quality(rssi, ber) != command_result::OK) {
        return "signal unknown";
    }
    if (rssi < 0 || rssi > 31) {
        return "no signal (check the antenna and the coverage)";
    }
    return "signal " + std::to_string(-113 + 2 * rssi) + " dBm";
}

/*******************************************************************************
 * SIM
 ******************************************************************************/

/**
 * @brief Log the remaining PIN / PUK attempts (Telit AT#PCT)
 */
static void _logPinAttempts(DCE *dce)
{
    std::string out;
    if (_at(dce, "AT#PCT", out) == command_result::OK) {
        std::string left = _field(out, "#PCT:");
        if (!left.empty()) {
            ESP_LOGE(TAG, "Attempts left before the SIM is blocked: %s", left.c_str());
        }
    }
}

/**
 * @brief Check the SIM, enter the PIN if needed and given
 * @return true if the SIM is ready
 */
static bool _checkSim(DCE *dce)
{
    std::string out;

    for (uint32_t t = 0; t <= MODEM_SIM_READY_MS; t += 1000) {
        command_result res = _at(dce, "AT+CPIN?", out);
        std::string cpin = _field(out, "+CPIN:");

        if (res == command_result::OK && cpin == "READY") {
            return true;
        }

        if (res == command_result::OK && cpin == "SIM PIN") {
            char pin[MODEM_PIN_MAX_LEN];
            bool pinNew;
            taskENTER_CRITICAL(&_cfgLock);
            memcpy(pin, _pin, sizeof(pin));
            pinNew = _pinNew;
            _pinNew = false;    // Tried once only: a wrong PIN must not block the SIM
            taskEXIT_CRITICAL(&_cfgLock);

            if (pin[0] == '\0') {
                if (_setStatus(ModemStatus::SIM_PIN_REQUIRED)) {
                    ESP_LOGE(TAG, "SIM PIN required: call Modem::setPin() with the PIN of the SIM card");
                }
                return false;
            }
            if (!pinNew) {
                return false;   // Already refused: wait for a new setPin()
            }
            std::string cmd = std::string("AT+CPIN=\"") + pin + "\"";
            res = _at(dce, cmd.c_str(), out, MODEM_PIN_TIMEOUT_MS);
            if (res != command_result::OK) {
                _setStatus(ModemStatus::SIM_PIN_WRONG);
                ESP_LOGE(TAG, "SIM PIN refused (%s): not retried, call Modem::setPin() with the right PIN",
                         _errorText(res, out).c_str());
                _logPinAttempts(dce);
                return false;
            }
            ESP_LOGI(TAG, "SIM PIN accepted");
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;   // Wait for READY
        }

        if (res == command_result::OK && cpin == "SIM PUK") {
            if (_setStatus(ModemStatus::SIM_PUK_REQUIRED)) {
                ESP_LOGE(TAG, "SIM blocked after too many wrong PINs: unlock it with its PUK code (in a phone)");
                _logPinAttempts(dce);
            }
            return false;
        }

        std::string err = (res == command_result::OK) ? ("+CPIN: " + cpin) : _errorText(res, out);
        if (err.find("not inserted") != std::string::npos) {
            if (_setStatus(ModemStatus::SIM_NOT_INSERTED)) {
                ESP_LOGE(TAG, "No SIM card detected: check that a SIM is inserted");
            }
            return false;
        }
        if (err.find("busy") != std::string::npos || err.find("not ready") != std::string::npos) {
            vTaskDelay(pdMS_TO_TICKS(1000));    // SIM still initializing
            continue;
        }
        if (_setStatus(ModemStatus::SIM_ERROR)) {
            ESP_LOGE(TAG, "SIM error: %s", err.c_str());
        }
        return false;
    }
    if (_setStatus(ModemStatus::SIM_ERROR)) {
        ESP_LOGE(TAG, "SIM not ready after %d ms", MODEM_SIM_READY_MS);
    }
    return false;
}

/*******************************************************************************
 * Network registration
 ******************************************************************************/

/**
 * @brief EMM reject cause (3GPP TS 24.301 annex A) as text
 */
static const char *_emmCauseStr(int cause)
{
    switch (cause) {
    case 2:   return "IMSI unknown in HSS (SIM not provisioned or not activated)";
    case 3:   return "illegal UE (SIM rejected by the network)";
    case 5:   return "IMEI not accepted";
    case 6:   return "illegal ME (device rejected by the network)";
    case 7:   return "EPS services not allowed (no data subscription?)";
    case 8:   return "EPS and non-EPS services not allowed (SIM not activated, no credit or no roaming agreement?)";
    case 9:   return "UE identity cannot be derived by the network";
    case 10:  return "implicitly detached";
    case 11:  return "PLMN not allowed";
    case 12:  return "tracking area not allowed";
    case 13:  return "roaming not allowed in this tracking area";
    case 14:  return "EPS services not allowed in this PLMN";
    case 15:  return "no suitable cells in tracking area";
    case 17:  return "network failure";
    case 19:  return "ESM failure (default bearer refused: wrong APN or no data subscription?)";
    case 22:  return "congestion";
    case 35:  return "requested service option not authorized in this PLMN";
    case 111: return "protocol error, unspecified";
    default:  return "see 3GPP TS 24.301";
    }
}

/**
 * @brief EMM reject cause from the +CEER text (Qualcomm based modules, ex: "EMM_CAUSE_ILLEGAL_UE").
 * Some modules report a reject with +CEREG stat 0 (not searching) and no cause, but give it in +CEER.
 *
 * @return EMM cause, -1 if the text is not a known reject cause
 */
static int _emmCauseFromCeer(const std::string &ceer)
{
    static const struct {
        const char *name;
        int cause;
    } causes[] = {
        /* Longest names first: "EPS_SERVICES_NOT_ALLOWED" is part of other names */
        { "EPS_AND_NON_EPS_SERVICES_NOT_ALLOWED", 8 },
        { "EPS_SERVICES_NOT_ALLOWED_IN_THIS_PLMN", 14 },
        { "EPS_SERVICES_NOT_ALLOWED", 7 },
        { "IMSI_UNKNOWN_IN_HSS", 2 },
        { "ILLEGAL_UE", 3 },
        { "IMEI_NOT_ACCEPTED", 5 },
        { "ILLEGAL_ME", 6 },
        { "PLMN_NOT_ALLOWED", 11 },
        { "TRACKING_AREA_NOT_ALLOWED", 12 },
        { "ROAMING_NOT_ALLOWED", 13 },
        { "NO_SUITABLE_CELLS", 15 },
        { "ESM_FAILURE", 19 },
        { "CONGESTION", 22 },
        { "NOT_AUTHORIZED_FOR_THIS_CSG", 25 },
    };
    if (ceer.find("EMM_CAUSE") == std::string::npos) {
        return -1;
    }
    for (const auto &c : causes) {
        if (ceer.find(c.name) != std::string::npos) {
            return c.cause;
        }
    }
    return -1;
}

/**
 * @brief Read +CEREG: <n>,<stat>[,[<tac>],[<ci>],[<AcT>][,<cause_type>,<reject_cause>]]
 *
 * @param stat Registration state, -1 if unknown
 * @param cause EMM reject cause, -1 if not given (needs AT+CEREG=3)
 * @param err Error text if the command failed
 * @return true if the command succeeded
 */
static bool _getCereg(DCE *dce, int *stat, int *cause, std::string &err)
{
    std::string out;
    *stat = -1;
    *cause = -1;
    command_result res = _at(dce, "AT+CEREG?", out);
    std::string line = _field(out, "+CEREG:");
    if (res != command_result::OK || line.empty()) {
        err = _errorText(res, out);
        return false;
    }
    std::vector<std::string> fields;
    size_t start = 0;
    while (true) {
        size_t comma = line.find(',', start);
        fields.push_back(line.substr(start, (comma == std::string::npos) ? std::string::npos : comma - start));
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    if (fields.size() >= 2) {
        *stat = atoi(fields[1].c_str());
    }
    /* Reject cause: last field. The LE910Q1 adds empty fields before <cause_type>,<reject_cause>
     * (ex: +CEREG: 3,3,"6426","011B7508",7,,,,0,8), the 3GPP format has them at index 5 and 6. */
    if (fields.size() >= 7 && !fields.back().empty()) {
        *cause = atoi(fields.back().c_str());
    }
    return true;
}

/**
 * @brief Reject causes after which the SIM is invalid for LTE until the next radio off/on
 * (3GPP TS 24.301 5.5.1.2.5): the modem does not retry by itself, waiting is useless.
 * For the other causes (ex: #17 network failure, #22 congestion, #11/#13/#15 PLMN or area not allowed)
 * the modem retries, and another network may accept the SIM.
 */
static bool _isPermanentReject(int cause)
{
    switch (cause) {
    case 2: case 3: case 5: case 6: case 7: case 8:
        return true;
    default:
        return false;
    }
}

/* Manual network selection, when the networks picked by the automatic selection deny the registration
 * (ex: roaming SIM without agreement with this network). Only used by the modem task. */
static std::vector<std::string> _plmnsToTry;    // Networks still to try (numeric, ex: "20801")
static std::string _plmnManual;                 // Network selected by hand, "" = automatic selection
static bool _copsManual = false;                // The modem may be in manual selection: AT+COPS=0 needed
static int _rejectCause = -1;                   // Last reject cause seen by _waitRegistered(), -1 = none

/**
 * @brief Operator the modem is trying (AT+COPS?), "" if none
 */
static std::string _operatorText(DCE *dce)
{
    std::string op;
    int act = -1;
    if (dce->get_operator_name(op, act) != command_result::OK) {
        return "";
    }
    return op;
}

/**
 * @brief Scan the networks in range (AT+COPS=?, up to 3 min) and log each one with its state.
 * +COPS: (<stat>,"<long>","<short>","<numeric>"[,<AcT>]),...,,(<modes>),(<formats>)
 *
 * @return LTE networks to try by hand (numeric): neither the current one (the one denying) nor forbidden
 */
static std::vector<std::string> _scanOperators(DCE *dce)
{
    std::vector<std::string> plmns;
    static const char *const statStr[] = { "unknown", "available", "current", "forbidden" };
    std::string out;
    ESP_LOGI(TAG, "Scanning the networks in range (up to 3 min)...");
    command_result res = _at(dce, "AT+COPS=?", out, MODEM_COPS_TIMEOUT_MS);
    if (res != command_result::OK) {
        ESP_LOGW(TAG, "Network scan failed: %s", _errorText(res, out).c_str());
        return plmns;
    }
    int count = 0;
    size_t pos = 0;
    while ((pos = out.find('(', pos)) != std::string::npos) {
        size_t end = out.find(')', pos);
        if (end == std::string::npos) {
            break;
        }
        std::string group = out.substr(pos + 1, end - pos - 1);
        pos = end + 1;
        if (group.find('"') == std::string::npos) {
            continue;   // Trailing ranges of supported modes and formats
        }
        std::vector<std::string> quoted;
        size_t q = 0;
        while ((q = group.find('"', q)) != std::string::npos) {
            size_t q2 = group.find('"', q + 1);
            if (q2 == std::string::npos) {
                break;
            }
            quoted.push_back(group.substr(q + 1, q2 - q - 1));
            q = q2 + 1;
        }
        int stat = atoi(group.c_str());
        size_t lastComma = group.rfind(',');
        int act = (lastComma != std::string::npos && group.find('"', lastComma) == std::string::npos)
                  ? atoi(group.c_str() + lastComma + 1) : -1;
        ESP_LOGI(TAG, "  %-16s %-6s AcT %d: %s", quoted.empty() ? "?" : quoted[0].c_str(),
                 (quoted.size() >= 3) ? quoted[2].c_str() : "?", act,
                 (stat >= 0 && stat <= 3) ? statStr[stat] : "?");
        count++;
        if (quoted.size() >= 3 && !quoted[2].empty() && stat != 2 && stat != 3 && (act == 7 || act < 0)) {
            plmns.push_back(quoted[2]);
        }
    }
    if (count == 0) {
        ESP_LOGW(TAG, "No network in range: %s", _oneLine(out).c_str());
    }
    return plmns;
}

/**
 * @brief Poll +CEREG until registered (home or roaming), timeout, USB gone, stop(), setApn() or setPin().
 * Each new state is logged once, errors with their cause. The last reject cause is kept in _rejectCause.
 *
 * @param manual Network selected by hand: a reject ends the wait (the modem stays on this network)
 */
static bool _waitRegistered(DCE *dce, uint32_t timeout_ms, bool manual)
{
    int last = -2;
    int lastCause = -2;
    int stat = -1;
    int cause = -1;
    std::string err;

    _rejectCause = -1;
    _setStatus(ModemStatus::SEARCHING);
    for (uint32_t t = 0; t < timeout_ms; t += MODEM_REG_POLL_MS) {
        if (xEventGroupGetBits(_events) & (USB_GONE_BIT | WAKE_BIT)) {
            return false;
        }
        bool ok = _getCereg(dce, &stat, &cause, err);
        if (stat == CEREG_HOME || stat == CEREG_ROAMING) {
            return true;
        }
        if (stat == CEREG_DENIED && cause != lastCause) {
            last = -2;  // Logged again if the modem is rejected with another cause (ex: by another network)
        }
        if (stat != last) {
            int prev = last;
            last = stat;
            if (!ok) {
                ESP_LOGW(TAG, "Cannot read the registration state: %s", err.c_str());
            } else if (stat == CEREG_DENIED) {
                _setStatus(ModemStatus::DENIED);
                lastCause = cause;
                _rejectCause = cause;
                std::string op = _operatorText(dce);
                std::string by = op.empty() ? "" : " ('" + op + "')";
                if (cause >= 0) {
                    ESP_LOGE(TAG, "Network found but registration denied by the operator%s: cause %d, %s",
                             by.c_str(), cause, _emmCauseStr(cause));
                } else {
                    ESP_LOGE(TAG, "Network found but registration denied by the operator%s: %s",
                             by.c_str(), _getCeer(dce).c_str());
                }
                if (manual || cause < 0 || _isPermanentReject(cause)) {
                    return false;   // Next network, or next attempt after the backoff
                }
                /* Temporary reject: the modem retries and may select another network by itself. Turning
                 * the radio off now would reset its attempt counter and keep it on the same network. */
                ESP_LOGW(TAG, "The modem retries and may try another network");
            } else if (stat == CEREG_SEARCHING) {
                _setStatus(ModemStatus::SEARCHING);
                ESP_LOGI(TAG, "Searching for a network...");
            } else if (stat == CEREG_NOT_SEARCHING) {
                /* Searching then stopped: some modules report an attach reject this way, the cause
                 * being only in +CEER. No retry until the next attempt (the SIM is barred for now). */
                std::string ceer = _getCeer(dce);
                int ceerCause = _emmCauseFromCeer(ceer);
                if (ceerCause >= 0 && prev == CEREG_SEARCHING) {   // Else may be the error of a previous attempt
                    _setStatus(ModemStatus::DENIED);
                    _rejectCause = ceerCause;
                    ESP_LOGE(TAG, "Network found but registration denied by the operator: cause %d, %s",
                             ceerCause, _emmCauseStr(ceerCause));
                    return false;
                }
                ESP_LOGW(TAG, "Not registered and not searching (no operator available?), %s%s%s",
                         _signalText(dce).c_str(), ceer.empty() ? "" : ", last error: ", ceer.c_str());
                std::string out;
                _at(dce, "AT+COPS?", out);  // Debug: operator selection mode
            } else if (stat == CEREG_UNKNOWN) {
                ESP_LOGW(TAG, "Registration state unknown (out of coverage?)");
            }
        }
        xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(MODEM_REG_POLL_MS));
    }

    if (stat == CEREG_DENIED) {
        ESP_LOGE(TAG, "Not registered after %d s: denied by the operator", MODEM_REG_TIMEOUT_MS / 1000);
    } else {
        _setStatus(ModemStatus::NOT_REGISTERED);
        std::string ceer = _getCeer(dce);
        ESP_LOGE(TAG, "Not registered after %d s (%s%s%s), retrying", MODEM_REG_TIMEOUT_MS / 1000,
                 _signalText(dce).c_str(), ceer.empty() ? "" : ", last error: ", ceer.c_str());
    }
    return false;
}

/**
 * @brief Registration denied: choose the next network to select by hand.
 * After a deny with the automatic selection, scans the networks in range and tries them one by one.
 * Once all of them denied, back to the automatic selection (and a new scan at the next deny).
 *
 * @return true if there is a network to try now, false to wait for the backoff
 */
static bool _nextNetwork(DCE *dce)
{
    if (_rejectCause >= 0 && _isPermanentReject(_rejectCause)) {
        return false;   // SIM invalid for LTE: another network would deny it too
    }
    if (_plmnManual.empty()) {
        _plmnsToTry = _scanOperators(dce);
        if (_plmnsToTry.empty()) {
            ESP_LOGW(TAG, "No other network to try");
            return false;
        }
    }
    if (_plmnsToTry.empty()) {
        ESP_LOGE(TAG, "All networks in range denied the registration (SIM not activated or no roaming "
                 "agreement?), back to automatic selection");
        _plmnManual.clear();
        return false;
    }
    _plmnManual = _plmnsToTry.front();
    _plmnsToTry.erase(_plmnsToTry.begin());
    ESP_LOGW(TAG, "Trying network %s", _plmnManual.c_str());
    return true;
}

/**
 * @brief Set the APN, remove other PDP contexts and force a new LTE attach
 * (on the network selected by hand if any, else with the automatic selection)
 */
static void _configureNetwork(DCE *dce)
{
    char apn[sizeof(_apn)];
    taskENTER_CRITICAL(&_cfgLock);
    memcpy(apn, _apn, sizeof(apn));
    _apnChanged = false;
    taskEXIT_CRITICAL(&_cfgLock);

    /* Also given to esp_modem: it sends AT+CGDCONT again with its own copy when entering data mode */
    dce->get_module()->configure_pdp_context(std::make_unique<PdpContext>(apn));

    ESP_LOGI(TAG, "APN: %s", (apn[0] != '\0') ? apn : "automatic (provided by the network)");
    PdpContext pdp(apn);
    command_result res = dce->set_pdp_context(pdp);
    if (res != command_result::OK) {
        ESP_LOGW(TAG, "Setting the APN failed (%s)", _resultStr(res));
    }
    std::string out;
    _at(dce, "AT+CGDCONT=2", out); // Undefine context 2 (may be auto-provisioned by the operator)
    _at(dce, "AT+CGDCONT?", out);  // Debug: contexts actually used for the attach

    /* Radio off/on: the modem retries the attach with the new APN */
    _atCheck(dce, "AT+CFUN=4");
    vTaskDelay(pdMS_TO_TICKS(2000));
    _atCheck(dce, "AT+CFUN=1");

    /* Network selection. AT+COPS=1 answers after the registration attempt: its error (ex: the network
     * denies) is only logged at debug level, the state is then read by _waitRegistered(). */
    if (!_plmnManual.empty()) {
        std::string cmd = "AT+COPS=1,2,\"" + _plmnManual + "\",7";
        _at(dce, cmd.c_str(), out, MODEM_COPS_TIMEOUT_MS);
        _copsManual = true;
    } else if (_copsManual) {
        _at(dce, "AT+COPS=0", out, MODEM_COPS_TIMEOUT_MS);
        _copsManual = false;
    }
}

/**
 * @brief Settings applied once per USB connection
 */
static void _setupModem(DCE *dce)
{
    std::string out;
    _at(dce, "ATE0", out);          // No echo
    _atCheck(dce, "AT+CMEE=2");     // Verbose errors (+CME ERROR: <text>)
    if (_at(dce, "AT+CEREG=3", out) != command_result::OK) {   // Registration state with reject cause
        _atCheck(dce, "AT+CEREG=2");
    }
    /* Back to the automatic network selection: a manual one may be stored by the modem */
    _plmnManual.clear();
    _plmnsToTry.clear();
    _copsManual = true;     // AT+COPS=0 sent by the next _configureNetwork()

    /* Status LED: GPIO1 in alternate function, then LED mode 12 */
    _atCheck(dce, "AT#GPIO=1,0,2");
    _atCheck(dce, "AT#SLED=12");
}

/**
 * @brief No SIM detected: force the modem to read the SIM again (minimum functionality then radio off).
 * Without it, a SIM inserted after the modem power-on is only seen at the next power cycle.
 */
static void _simRefresh(DCE *dce)
{
    std::string out;
    ESP_LOGD(TAG, "No SIM: SIM interface reset");
    _at(dce, "AT+CFUN=0", out, MODEM_PIN_TIMEOUT_MS);
    vTaskDelay(pdMS_TO_TICKS(1000));
    _at(dce, "AT+CFUN=4", out, MODEM_PIN_TIMEOUT_MS);
}


/**
 * @brief Failed attempt: radio off, then wait before the next one (doubled each time, reset by
 * setApn(), setPin(), stop() or end()). Avoids hammering the network, which some operators penalize.
 */
static void _backoff(DCE *dce, bool *radioOn, uint32_t *backoffMs)
{
    if (*radioOn) {
        _atCheck(dce, "AT+CFUN=4");
        *radioOn = false;
    }
    ESP_LOGW(TAG, "Radio off, next attempt in %lu s", (unsigned long)(*backoffMs / 1000));
    EventBits_t bits = xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(*backoffMs));
    if (bits & WAKE_BIT) {
        *backoffMs = MODEM_BACKOFF_MIN_MS;  // New settings: retry at once, from the shortest delay
    } else if (!(bits & USB_GONE_BIT)) {
        *backoffMs = (*backoffMs * 2 > MODEM_BACKOFF_MAX_MS) ? MODEM_BACKOFF_MAX_MS : *backoffMs * 2;
    }
}

/**
 * @brief Connection task: USB presence and power, SIM, registration, PPP, reconnection. Stops on end().
 */
void Modem::_task(void *arg)
{
    struct esp_modem_usb_term_config usb_config = ESP_MODEM_DEFAULT_USB_CONFIG(MODEM_USB_VID, MODEM_USB_PID, MODEM_USB_INTF);
    usb_config.install_usb_host = false;    // Done by begin()
    usb_config.xCoreID = MODEM_TASK_CORE;   // CDC-ACM driver task
    esp_modem_dte_config_t dte_config = ESP_MODEM_DTE_DEFAULT_USB_CONFIG(usb_config);
    dte_config.task_priority = MODEM_CDC_TASK_PRIO;
    esp_modem_dce_config_t dce_config = ESP_MODEM_DCE_DEFAULT_CONFIG(_apn);
    uint32_t backoffMs = MODEM_BACKOFF_MIN_MS;

    while (!_quitting()) {
        xEventGroupClearBits(_events, CONNECTED_BIT | DISCONNECTED_BIT | USB_GONE_BIT);

        /* Power-on pulse only if the modem is not on USB (off, or gone and not back).
         * create_usb_dte() can't be given a timeout: without C++ exceptions it aborts. */
        if (!_usbPresent(MODEM_USB_PRESENT_MS)) {
            if (_quitting()) {
                break;
            }
            ESP_LOGD(TAG, "Modem not on USB after %d ms, power on", MODEM_USB_PRESENT_MS);
            _powerOn();
            if (!_usbPresent(MODEM_USB_BOOT_MS)) {
                if (!_quitting() && _setStatus(ModemStatus::NO_MODEM)) {
                    ESP_LOGE(TAG, "Modem not detected on USB %d s after power on (power supply?), retrying",
                             MODEM_USB_BOOT_MS / 1000);
                }
                continue;
            }
        }

        /* Blocks until the modem enumerates on USB */
        std::shared_ptr<DTE> dte = create_usb_dte(&dte_config);
        if (dte == nullptr) {
            ESP_LOGE(TAG, "Failed to create USB DTE");
            xEventGroupWaitBits(_events, QUIT_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
            continue;
        }
        dte->set_error_cb(_onUsbError);

        std::unique_ptr<DCE> dce = create_generic_dce(&dce_config, dte, _netif);
        if (dce == nullptr) {
            ESP_LOGE(TAG, "Failed to create DCE");
            xEventGroupWaitBits(_events, QUIT_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
            continue;
        }
        ESP_LOGI(TAG, "Modem detected on USB");
        _setStatus((xEventGroupGetBits(_events) & RUN_BIT) ? ModemStatus::SEARCHING : ModemStatus::OFF);

        /* The modem may still be in data mode (ex: ESP reset without modem power cycle). Only probed
         * if it does not answer AT: the autodetection also probes CMUX, which logs warnings. */
        bool answers = false;
        for (int i = 0; i < 3 && !answers; i++) {
            answers = (dce->sync() == command_result::OK);
        }
        if (!answers && dce->set_mode(modem_mode::AUTODETECT) && dce->get_mode() == modem_mode::DATA_MODE) {
            dce->set_mode(modem_mode::COMMAND_MODE);
        }

        bool radioOn = true;    // CFUN=1 at modem power-on: turned off below if not started
        int atFails = 0;
        bool setupDone = false;

        while (!(xEventGroupGetBits(_events) & (USB_GONE_BIT | QUIT_BIT))) {

            if (dce->sync() != command_result::OK) {
                if (++atFails >= MODEM_AT_FAIL_MAX) {
                    /* On USB but stuck: power cycle. Once it has left USB, the outer
                     * loop sees it absent and sends the power-on pulse. */
                    ESP_LOGE(TAG, "Modem not answering AT commands (%d tries): power cycle", atFails);
                    _powerOff();
                    xEventGroupWaitBits(_events, USB_GONE_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(MODEM_USB_OFF_MS));
                    break;
                }
                ESP_LOGD(TAG, "No AT response, retrying");
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            atFails = 0;

            if (!setupDone) {
                _setupModem(dce.get());
                setupDone = true;
            }

            /* Stopped: radio off, wait for start() or end() */
            if (!(xEventGroupGetBits(_events) & RUN_BIT)) {
                _setStatus(ModemStatus::OFF);
                backoffMs = MODEM_BACKOFF_MIN_MS;
                if (radioOn) {
                    _atCheck(dce.get(), "AT+CFUN=4");
                    radioOn = false;
                }
                xEventGroupWaitBits(_events, RUN_BIT | USB_GONE_BIT | QUIT_BIT, pdFALSE, pdFALSE, portMAX_DELAY);
                continue;
            }
            xEventGroupClearBits(_events, WAKE_BIT);

            /* SIM: not ready (no SIM, PIN...) -> checked again later, or at once after setPin() */
            if (!_checkSim(dce.get())) {
                EventBits_t bits = xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT | QUIT_BIT, pdFALSE,
                                                       pdFALSE, pdMS_TO_TICKS(MODEM_SIM_RETRY_MS));
                if (!(bits & (USB_GONE_BIT | QUIT_BIT)) && Modem::getStatus() == ModemStatus::SIM_NOT_INSERTED) {
                    _simRefresh(dce.get());     // Hot insertion: the modem does not read the SIM again by itself
                    radioOn = false;            // Radio turned on again once the SIM is ready
                }
                continue;
            }

            taskENTER_CRITICAL(&_cfgLock);
            bool apnChanged = _apnChanged;
            taskEXIT_CRITICAL(&_cfgLock);
            int stat, cause;
            std::string err;
            _getCereg(dce.get(), &stat, &cause, err);
            if (apnChanged || !radioOn || (stat != CEREG_HOME && stat != CEREG_ROAMING)) {
                _configureNetwork(dce.get());   // Ends with AT+CFUN=1
                radioOn = true;
            }

            if (!_waitRegistered(dce.get(), MODEM_REG_TIMEOUT_MS, !_plmnManual.empty())) {
                if (!(xEventGroupGetBits(_events) & (USB_GONE_BIT | WAKE_BIT))) {
                    if (Modem::getStatus() == ModemStatus::DENIED && _nextNetwork(dce.get())) {
                        continue;   // Another network at once (selected by _configureNetwork())
                    }
                    _backoff(dce.get(), &radioOn, &backoffMs);  // Timeout (logged with its cause)
                }
                continue;
            }
            _setStatus(ModemStatus::REGISTERED);

            int rssi = 99, ber = 99;
            dce->get_signal_quality(rssi, ber);
            _csq = rssi;    // No AT command in data mode (no CMUX): kept for the session
            std::string op;
            int act = -1;
            dce->get_operator_name(op, act);
            int dbm = 0;
            if (Modem::getRssi(&dbm)) {
                ESP_LOGI(TAG, "Registered on '%s' (%s), signal %d dBm", op.c_str(),
                         (stat == CEREG_ROAMING) ? "roaming" : "home", dbm);
            } else {
                ESP_LOGI(TAG, "Registered on '%s', signal unknown", op.c_str());
            }

            xEventGroupClearBits(_events, CONNECTED_BIT | DISCONNECTED_BIT);
            if (!dce->set_mode(modem_mode::DATA_MODE)) {
                std::string ceer = _getCeer(dce.get());
                ESP_LOGE(TAG, "Data connection refused%s%s (wrong APN or no data subscription?)",
                         ceer.empty() ? "" : ": ", ceer.c_str());
                _backoff(dce.get(), &radioOn, &backoffMs);
                continue;
            }

            EventBits_t bits = xEventGroupWaitBits(_events, CONNECTED_BIT | USB_GONE_BIT | WAKE_BIT, pdFALSE,
                                                   pdFALSE, pdMS_TO_TICKS(MODEM_GOT_IP_TIMEOUT_MS));
            if (bits & USB_GONE_BIT) {
                break;
            }
            bool noIp = false;
            if ((bits & CONNECTED_BIT) && !(bits & WAKE_BIT)) {
                backoffMs = MODEM_BACKOFF_MIN_MS;
                /* Connected: stay here until the link is lost, stop(), setApn(), setPin() or end() */
                bits = xEventGroupWaitBits(_events, DISCONNECTED_BIT | USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                           portMAX_DELAY);
                if (bits & USB_GONE_BIT) {
                    break;
                }
            } else if (!(bits & WAKE_BIT)) {
                noIp = true;
            }

            /* Back to command mode then retry (at once after stop(), setApn(), setPin() or end()) */
            dce->set_mode(modem_mode::COMMAND_MODE);
            if (noIp) {
                std::string ceer = _getCeer(dce.get());
                ESP_LOGE(TAG, "No IP address after %d s%s%s (wrong APN or no data subscription?)",
                         MODEM_GOT_IP_TIMEOUT_MS / 1000, ceer.empty() ? "" : ": ", ceer.c_str());
                _backoff(dce.get(), &radioOn, &backoffMs);
            } else if (!(xEventGroupGetBits(_events) & WAKE_BIT)) {
                /* Connection lost: new attempt soon */
                xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
            }
        }

        if (_quitting()) {
            /* end(): radio off, the modem stays powered */
            if (!(xEventGroupGetBits(_events) & USB_GONE_BIT) && radioOn) {
                _atCheck(dce.get(), "AT+CFUN=4");
            }
            dce.reset();
            dte.reset();
            break;
        }

        ESP_LOGW(TAG, "Modem lost, waiting for it on USB");
        _setStatus(ModemStatus::NO_MODEM);
        dce.reset();
        dte.reset();
    }

    xEventGroupSetBits(_events, TASK_DONE_BIT);
    vTaskDelete(NULL);
}
