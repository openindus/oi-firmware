/**
 * @file EncoderCmd.h
 * @brief EncoderCmd class definition
 * @author Kévin Lefeuvre (kevin.lefeuvre@openindus.com)
 * @copyright (c) [2025] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#pragma once

#include "Slave.h"
#include "Encoder.h"
#include "Master.h"

#if defined(CONFIG_MODULE_MASTER)

class EncoderCmd
{
private:
    ModuleControl* _module;
    int _instance;

public:
    EncoderCmd(ModuleControl* module, int instance) : 
        _module(module), _instance(instance) {}
    
    ~EncoderCmd() {}

    int begin(DinNum_t A, DinNum_t B, int16_t ppr, EncoderDecoding_t decoding = ENCODER_X2);
    void end(void);

    int getIndex(void) const { return _instance; }

    void reset(void);
    int getRevolutions(void);
    int getPulses(void);
    float getAngle(void);
    float getSpeed(void);
};

#endif