/**
 * @file MotorStepperCmdHandler.cpp
 * @brief Stepper motor command handler
 * @author Kévin Lefeuvre (kevin.lefeuvre@openindus.com)
 * @copyright (c) [2025] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#include "MotorStepperCmdHandler.h"

#if defined(CONFIG_MODULE_SLAVE)

Encoder** MotorStepperCmdHandler::_encoders = nullptr;
int MotorStepperCmdHandler::_encoderCount = 0;
MotorNum_t MotorStepperCmdHandler::_motorNums[MOTOR_MAX] = {MOTOR_1, MOTOR_2};
TaskHandle_t MotorStepperCmdHandler::_waitTaskHandler[MOTOR_MAX] = {NULL, NULL};

void (*MotorStepperCmdHandler::_flagIsrCallback)(MotorNum_t, MotoStepperFlag_t) = {
    [](MotorNum_t motor, MotoStepperFlag_t flag) {
        Slave::sendEvent({EVENT_MOTOR_FLAG_INTERRUPT, (uint8_t)motor, (uint8_t)flag});
    }
};

void MotorStepperCmdHandler::_waitTask(void *pvParameters)
{
    MotorNum_t motor = *(MotorNum_t *)pvParameters;    
    MotorStepper::wait(motor); // Wait motor to be ready
    Slave::sendEvent({EVENT_MOTOR_READY, (uint8_t)motor}); // Send a CAN event to master

    /* The task deletes itself: clear the handle first, otherwise CMD_RESET later
       calls vTaskDelete() on a freed TCB. */
    _waitTaskHandler[motor] = nullptr;

    vTaskDelete(NULL); // Delete task
}

#endif