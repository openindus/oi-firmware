/**
 * @file Encoder.h
 * @brief Encoder class definition
 * @author Kévin Lefeuvre (kevin.lefeuvre@openindus.com)
 * @copyright (c) [2025] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#pragma once

#include "DigitalInputs.h"
#include "driver/gpio.h"
#include "driver/pulse_cnt.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"
#include <map>
#include <math.h>
#include <stdio.h>

#define ENCODER_NB_INSTANCE_MAX SOC_PCNT_UNITS_PER_GROUP

/**
 * @brief Edges counted per period of the quadrature signals
 */
typedef enum {
    ENCODER_X2 = 0, // both edges of A, B giving the direction
    ENCODER_X4 = 1, // both edges of A and of B: twice the counts of ENCODER_X2
} EncoderDecoding_t;

class Encoder
{
public:
    Encoder(int index, std::map<DinNum_t, gpio_num_t> dinGpioMap): 
        _ppr(0), 
        _revolutionCnt(0),
        _index(index), 
        _speed(0), 
        _dinGpioMap(dinGpioMap),
        _pcntUnit(nullptr),
        _pcntChannels{nullptr, nullptr},
        _speedTaskHandle(nullptr) {}

    ~Encoder() {}

    /**
     * @brief Encoder initialization
     *
     * @param A Digital input number A
     * @param B Digital input number B
     * @param ppr Counts per revolution, in the chosen decoding
     * @param decoding ENCODER_X2 (default) or ENCODER_X4
     * @return int
     */
    int begin(DinNum_t A, DinNum_t B, int16_t ppr, EncoderDecoding_t decoding = ENCODER_X2);

    /**
     * @brief Encoder end
     *
     */
    void end(void);

    /**
     * @brief Reset the number of pulses and revolutions
     *
     */
    void reset(void);

    /**
     * @brief Get the number of revolutions
     *
     * @return int number of revolutions
     */
    int getRevolutions(void);

    /**
     * @brief Get the number of pulses
     *
     * @return int number of pulses
     */
    int getPulses(void);

    /**
     * @brief Get the angle
     *
     * @return float angle in radians
     */
    float getAngle(void);

    /**
     * @brief Get the speed
     *
     * @return float speed in pulses per second
     */
    float getSpeed(void);

    /**
     * @brief Get the encoder instance index
     * @return int Encoder index
     */
    int getIndex(void) const { return _index; }

private:
    int16_t _ppr;
    int _revolutionCnt;
    int _index;
    float _speed;

    std::map<DinNum_t, gpio_num_t> _dinGpioMap;
    pcnt_unit_handle_t _pcntUnit;
    pcnt_channel_handle_t _pcntChannels[2];
    TaskHandle_t _speedTaskHandle;

    /* PCNT ISR handler */
    static bool _pcntIsrHandler(pcnt_unit_handle_t unit, const pcnt_watch_event_data_t *edata, void *user_ctx);

    /* @brief Task to calculate the speed of the encoder */
    static void _speedTask(void *pvParameter);
};
