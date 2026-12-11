/**
 * @file Stepper_closed_loop.cpp
 * @brief Position loop of a stepper motor on a linear scale, run by the OI-Stepper
 * @author Georges de Massol (georges.massol@openindus.com)
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#include "OpenIndus.h"
#include "Arduino.h"

Stepper stepper;

void setup(void)
{
    printf("Hello OpenIndus!\n");

    /* A scale of 1 mm per period on DIN_3 and DIN_4, every edge counted: 40 counts/mm */
    stepper.encoder[0]->begin(DIN_3, DIN_4, 30000, ENCODER_X4);

    /* 200 steps/rev at 1/16 step on a lead screw of 5 mm: 640 microsteps/mm, 16 per count */
    ClosedLoopConfig_t config = {
        .stepsPerCount = 16.0f,
        .maxSpeed = 400.0f,       // counts/s: 10 mm/s
        .minSpeed = 40.0f,        // counts/s: 1 mm/s
        .acceleration = 800.0f,   // counts/s²: 20 mm/s²
        .gain = 10.0f,            // 1/s
        .tolerance = 4,           // counts: 0.1 mm
        .maxDeviation = 1920,     // microsteps: 3 mm, more than the backlash of the screw
    };
    stepper.attachClosedLoop(MOTOR_1, 0, config);

    /* 50 mm from where the scale started counting */
    stepper.closedLoopMoveTo(MOTOR_1, 2000);
}

void loop(void)
{
    ClosedLoopStatus_t status;
    if (stepper.getClosedLoopStatus(MOTOR_1, &status) == 0) {
        printf("state: %d | position: %ld | target: %ld | deviation: %ld\n", status.state,
            (long)status.position, (long)status.target, (long)status.deviation);
    }
    delay(100);
}
