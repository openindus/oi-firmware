/**
 * @file EncoderCmd.cpp
 * @brief EncoderCmd class implementation
 * @author Kévin Lefeuvre (kevin.lefeuvre@openindus.com)
 * @copyright (c) [2025] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#include "EncoderCmd.h"

#if defined(CONFIG_MODULE_MASTER)

int EncoderCmd::begin(DinNum_t A, DinNum_t B, int16_t ppr, EncoderDecoding_t decoding)
{
    std::vector<uint8_t> msgBytes = {CALLBACK_ENCODER_BEGIN, (uint8_t)_instance, (uint8_t)A,
                                     (uint8_t)B};
    uint32_t pprBytes             = (uint32_t)ppr;  // 4 bytes on the bus
    uint8_t *ptr                  = reinterpret_cast<uint8_t *>(&pprBytes);
    msgBytes.insert(msgBytes.end(), ptr, ptr + sizeof(uint32_t));
    msgBytes.push_back((uint8_t)decoding);
    return _module->runCallback(msgBytes);
}

void EncoderCmd::end(void)
{
    std::vector<uint8_t> msgBytes = {CALLBACK_ENCODER_END, (uint8_t)_instance};
    _module->runCallback(msgBytes);
}

void EncoderCmd::reset(void)
{
    std::vector<uint8_t> msgBytes = {CALLBACK_ENCODER_RESET, (uint8_t)_instance};
    _module->runCallback(msgBytes);
}

int EncoderCmd::getRevolutions(void)
{
    std::vector<uint8_t> msgBytes = {CALLBACK_ENCODER_GET_REVOLUTIONS, (uint8_t)_instance};
    _module->runCallback(msgBytes);
    int *revolutions = reinterpret_cast<int *>(&msgBytes[2]);
    return *revolutions;
}

int EncoderCmd::getPulses(void)
{
    std::vector<uint8_t> msgBytes = {CALLBACK_ENCODER_GET_PULSES, (uint8_t)_instance};
    _module->runCallback(msgBytes);
    int *pulses = reinterpret_cast<int *>(&msgBytes[2]);
    return *pulses;
}

float EncoderCmd::getAngle(void)
{
    std::vector<uint8_t> msgBytes = {CALLBACK_ENCODER_GET_ANGLE, (uint8_t)_instance};
    _module->runCallback(msgBytes);
    float *angle = reinterpret_cast<float *>(&msgBytes[2]);
    return *angle;
}

float EncoderCmd::getSpeed(void)
{
    std::vector<uint8_t> msgBytes = {CALLBACK_ENCODER_GET_SPEED, (uint8_t)_instance};
    _module->runCallback(msgBytes);
    float *speed = reinterpret_cast<float *>(&msgBytes[2]);
    return *speed;
}

#endif