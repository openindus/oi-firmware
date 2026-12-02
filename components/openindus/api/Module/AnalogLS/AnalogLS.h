/**
 * @file AnalogLS.h
 * @brief Analog LS
 * @author Kevin Lefeuvre (kevin.lefeuvre@openindus.com)
 * @copyright (c) [2024] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#pragma once

#include "Common.h"
#include "Module.h"
#include "AnalogLSConfig.h"
#include "AnalogInputsLS.h"
#include "AnalogInputsLSCmdHandler.h"
#include "AnalogInputsLSCmd.h"

#if defined(CONFIG_OI_ANALOG_LS)

class AnalogLS:
    public Module,
    public AnalogInputsLS
{
public:

    static int init(void);
    static i2c_master_bus_handle_t _i2cBusHandle;
};

#elif defined(CONFIG_MODULE_MASTER) 

class AnalogLS :
    public ModuleControl, 
    public AnalogInputsLSCmd
{
public:

    AnalogLS(uint32_t sn = 0) : 
        ModuleControl(TYPE_OI_ANALOG_LS , sn),
        AnalogInputsLSCmd(this) {}
};

#endif