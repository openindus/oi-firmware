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

#define MODEM_AT_TIMEOUT_MS         3000
#define MODEM_PIN_TIMEOUT_MS        10000
#define MODEM_SIM_RETRY_MS          10000   // SIM not ready (no SIM, PIN...): checked again after this
#define MODEM_SIM_READY_MS          10000   // After a PIN: wait this long for +CPIN: READY
#define MODEM_DATA_RETRY_MS         5000
#define MODEM_GOT_IP_TIMEOUT_MS     60000
#define MODEM_REG_TIMEOUT_MS        120000
#define MODEM_REG_POLL_MS           2000

#define MODEM_APN_MAX_LEN           64
#define MODEM_PIN_MAX_LEN           9       // 8 digits + '\0'

/* Event bits */
#define CONNECTED_BIT       BIT0
#define DISCONNECTED_BIT    BIT1
#define USB_GONE_BIT        BIT2
#define RUN_BIT             BIT3    // start() / stop()
#define WAKE_BIT            BIT4    // stop(), setApn() or setPin(): leave the current wait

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
static portMUX_TYPE _cfgLock = portMUX_INITIALIZER_UNLOCKED;
static char _apn[MODEM_APN_MAX_LEN];    // Under _cfgLock
static bool _apnChanged = false;        // Under _cfgLock
static char _pin[MODEM_PIN_MAX_LEN];    // Under _cfgLock, "" = none
static bool _pinNew = false;            // Under _cfgLock: _pin not tried yet
static volatile int _csq = 99;          // Last AT+CSQ <rssi> before data mode, 99 = unknown
static volatile ModemStatus _status = ModemStatus::OFF;

/**
 * @brief Update the status
 * @return true if it changed (to log a state only once)
 */
static bool _setStatus(ModemStatus status)
{
    bool changed = (_status != status);
    _status = status;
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
    return _status;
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
    case 8:   return "EPS and non-EPS services not allowed";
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
    if (fields.size() >= 7 && !fields[6].empty()) {
        *cause = atoi(fields[6].c_str());
    }
    return true;
}

/**
 * @brief Poll +CEREG until registered (home or roaming), timeout, USB gone, stop(), setApn() or setPin().
 * Each new state is logged once, errors with their cause.
 */
static bool _waitRegistered(DCE *dce, uint32_t timeout_ms)
{
    int last = -2;
    int stat = -1;
    int cause = -1;
    std::string err;

    _setStatus(ModemStatus::SEARCHING);
    for (uint32_t t = 0; t < timeout_ms; t += MODEM_REG_POLL_MS) {
        if (xEventGroupGetBits(_events) & (USB_GONE_BIT | WAKE_BIT)) {
            return false;
        }
        bool ok = _getCereg(dce, &stat, &cause, err);
        if (stat == CEREG_HOME || stat == CEREG_ROAMING) {
            return true;
        }
        if (stat != last) {
            last = stat;
            if (!ok) {
                ESP_LOGW(TAG, "Cannot read the registration state: %s", err.c_str());
            } else if (stat == CEREG_DENIED) {
                _setStatus(ModemStatus::DENIED);
                if (cause >= 0) {
                    ESP_LOGE(TAG, "Network found but registration denied by the operator: cause %d, %s",
                             cause, _emmCauseStr(cause));
                } else {
                    ESP_LOGE(TAG, "Network found but registration denied by the operator: %s",
                             _getCeer(dce).c_str());
                }
            } else if (stat == CEREG_SEARCHING) {
                _setStatus(ModemStatus::SEARCHING);
                ESP_LOGI(TAG, "Searching for a network...");
            } else if (stat == CEREG_NOT_SEARCHING) {
                ESP_LOGW(TAG, "Not registered and not searching (no operator available?)");
            } else if (stat == CEREG_UNKNOWN) {
                ESP_LOGW(TAG, "Registration state unknown (out of coverage?)");
            }
        }
        xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(MODEM_REG_POLL_MS));
    }

    if (stat == CEREG_DENIED) {
        ESP_LOGE(TAG, "Not registered after %d s: denied by the operator, retrying", MODEM_REG_TIMEOUT_MS / 1000);
    } else {
        _setStatus(ModemStatus::NOT_REGISTERED);
        std::string ceer = _getCeer(dce);
        ESP_LOGE(TAG, "Not registered after %d s (%s%s%s), retrying", MODEM_REG_TIMEOUT_MS / 1000,
                 _signalText(dce).c_str(), ceer.empty() ? "" : ", last error: ", ceer.c_str());
    }
    return false;
}

/**
 * @brief Set the APN, remove other PDP contexts and force a new LTE attach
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

    /* Radio off/on: the modem retries the attach with the new APN */
    _atCheck(dce, "AT+CFUN=4");
    vTaskDelay(pdMS_TO_TICKS(2000));
    _atCheck(dce, "AT+CFUN=1");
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
    /* Status LED: GPIO1 in alternate function, then LED mode 12 */
    _atCheck(dce, "AT#GPIO=1,0,2");
    _atCheck(dce, "AT#SLED=12");
}

/**
 * @brief Connection task: USB presence and power, SIM, registration, PPP, reconnection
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
            ESP_LOGD(TAG, "Modem not on USB after %d ms, power on", MODEM_USB_PRESENT_MS);
            _powerOn();
            if (!_usbPresent(MODEM_USB_BOOT_MS)) {
                if (_setStatus(ModemStatus::NO_MODEM)) {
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

        while (!(xEventGroupGetBits(_events) & USB_GONE_BIT)) {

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

            /* Stopped: radio off, wait for start() */
            if (!(xEventGroupGetBits(_events) & RUN_BIT)) {
                _setStatus(ModemStatus::OFF);
                if (radioOn) {
                    _atCheck(dce.get(), "AT+CFUN=4");
                    radioOn = false;
                }
                xEventGroupWaitBits(_events, RUN_BIT | USB_GONE_BIT, pdFALSE, pdFALSE, portMAX_DELAY);
                continue;
            }
            xEventGroupClearBits(_events, WAKE_BIT);

            /* SIM: not ready (no SIM, PIN...) -> checked again later, or at once after setPin() */
            if (!_checkSim(dce.get())) {
                xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(MODEM_SIM_RETRY_MS));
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

            if (!_waitRegistered(dce.get(), MODEM_REG_TIMEOUT_MS)) {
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
                ESP_LOGE(TAG, "Data connection refused%s%s (wrong APN or no data subscription?), retry in %d s",
                         ceer.empty() ? "" : ": ", ceer.c_str(), MODEM_DATA_RETRY_MS / 1000);
                xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
                continue;
            }

            EventBits_t bits = xEventGroupWaitBits(_events, CONNECTED_BIT | USB_GONE_BIT | WAKE_BIT, pdFALSE,
                                                   pdFALSE, pdMS_TO_TICKS(MODEM_GOT_IP_TIMEOUT_MS));
            if (bits & USB_GONE_BIT) {
                break;
            }
            bool noIp = false;
            if ((bits & CONNECTED_BIT) && !(bits & WAKE_BIT)) {
                /* Connected: stay here until the link is lost, stop(), setApn() or setPin() */
                bits = xEventGroupWaitBits(_events, DISCONNECTED_BIT | USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                           portMAX_DELAY);
                if (bits & USB_GONE_BIT) {
                    break;
                }
            } else if (!(bits & WAKE_BIT)) {
                noIp = true;
            }

            /* Back to command mode then retry (at once after stop(), setApn() or setPin()) */
            dce->set_mode(modem_mode::COMMAND_MODE);
            if (noIp) {
                std::string ceer = _getCeer(dce.get());
                ESP_LOGE(TAG, "No IP address after %d s%s%s (wrong APN or no data subscription?), retrying",
                         MODEM_GOT_IP_TIMEOUT_MS / 1000, ceer.empty() ? "" : ": ", ceer.c_str());
            }
            if (!(xEventGroupGetBits(_events) & WAKE_BIT)) {
                xEventGroupWaitBits(_events, USB_GONE_BIT | WAKE_BIT, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(MODEM_DATA_RETRY_MS));
            }
        }

        ESP_LOGW(TAG, "Modem lost, waiting for it on USB");
        _setStatus(ModemStatus::NO_MODEM);
        dce.reset();
        dte.reset();
    }
}
