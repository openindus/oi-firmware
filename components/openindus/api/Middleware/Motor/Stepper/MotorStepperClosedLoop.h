/**
 * @file MotorStepperClosedLoop.h
 * @brief Position control of a stepper motor on an encoder, run by the OI-Stepper itself
 * @author Georges de Massol (georges.massol@openindus.com)
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 *
 * @details The encoder (a linear scale on the carriage, say) is the position; the steps of the
 * motor are only its speed. Every 5 ms, the loop reads the encoder and asks the powerSTEP01 to
 * run (Run command) at the speed that brings the error e = target - position to zero without
 * passing it, the "square root controller":
 *
 *     speed = gain * |e|                                  when |e| <= acceleration / gain^2
 *     speed = sqrt(2 * acceleration * (|e| - acceleration / (2 * gain^2)))   beyond
 *
 * between minSpeed and maxSpeed, in the direction of e. Far from the target the motor runs at
 * maxSpeed; the root is the speed from which the axis stops exactly at the target at the given
 * deceleration; near it, the speed falls in proportion to the error, down to minSpeed, so that
 * the last counts, and a backlash taken up on the way, are not covered at a crawl. The hard stop
 * on the target comes within a period: minSpeed * 5 ms past it at most, a fraction of a count at
 * usual settings. The powerSTEP01 ramps between two speeds at its own ACC and DEC, set to
 * acceleration and twice acceleration, so that it follows the decreasing speeds of the root.
 *
 * The approach ends as the encoder reaches or passes the target: the motor stops at once (hard
 * stop: it keeps its holding torque). Approaching in the direction of the move, the loop never
 * reverses near the target, so the backlash of the mechanics is always taken in the same
 * direction and plays no part in the final position. Within tolerance, the target is reached and
 * the loop lets go of the motor: nothing moves it until the next command. Past the target by more
 * than tolerance, the loop approaches again from the other side, five times at most.
 *
 * The loop fails, stopping the motor, when the motor and the encoder disagree: the spread of
 * (motor position - encoder position * stepsPerCount) during an approach exceeds maxDeviation.
 * It covers a stalled or slipping motor, a lost encoder, a wrong sign or ratio. Backlash moves
 * the motor without the encoder, so maxDeviation must exceed it. A stall flag of the powerSTEP01
 * stops the motor too; the master reads the flags and handles them.
 *
 * Any other motion command of MotorStepper (stop, run, moveAbsolute, moveRelative, homing) and
 * the limit switches end the loop of the motor, which stays attached: moveTo() starts it again.
 */

#pragma once

#include "MotorStepper.h"
#include "Encoder.h"

/**
 * @brief Settings of the loop of a motor, in encoder counts and microsteps
 */
typedef struct __attribute__((packed)) {
    float stepsPerCount;    // microsteps per encoder count; negative when a FORWARD run lowers the count
    float maxSpeed;         // counts/s
    float minSpeed;         // counts/s: the slowest approach, for the last counts and the backlash
    float acceleration;    // counts/s², also the deceleration of the approach
    float gain;             // 1/s: the speed near the target is gain * error
    uint16_t tolerance;     // counts: the error allowed at the end of an approach
    uint16_t maxDeviation;  // microsteps: the spread allowed between motor and encoder, backlash included
} ClosedLoopConfig_t;

typedef enum : uint8_t {
    CLOSED_LOOP_OFF     = 0,  // no encoder attached
    CLOSED_LOOP_IDLE    = 1,  // attached, no target, or stopped from outside
    CLOSED_LOOP_MOVING  = 2,  // approaching the target
    CLOSED_LOOP_REACHED = 3,  // stopped within tolerance of the target, the motor left alone
    CLOSED_LOOP_FAILED  = 4,  // stopped by the loop: see ClosedLoopError_t
} ClosedLoopState_t;

typedef enum : uint8_t {
    CLOSED_LOOP_ERROR_NONE        = 0,
    CLOSED_LOOP_ERROR_DEVIATION   = 1,  // motor and encoder disagree by more than maxDeviation
    CLOSED_LOOP_ERROR_NOT_SETTLED = 2,  // five approaches in a row ended out of tolerance
} ClosedLoopError_t;

typedef struct __attribute__((packed)) {
    ClosedLoopState_t state;
    ClosedLoopError_t error;
    int32_t position;     // counts
    int32_t target;       // counts
    int32_t deviation;    // microsteps: the spread of motor - encoder during the last approach
    uint16_t approaches;  // approaches since the last moveTo(), the first one included
} ClosedLoopStatus_t;

/**
 * @brief One period of the loop, kept for tuning
 */
typedef struct __attribute__((packed)) {
    uint32_t timeMs;
    int32_t position;  // counts
    int32_t motor;     // microsteps
    float speed;       // counts/s asked, signed
} ClosedLoopSample_t;

class MotorStepperClosedLoop
{
public:
    /**
     * @brief Close the loop of a motor on an encoder already begun. Attached again to the same
     * encoder, the loop keeps its state and takes the new settings, its ramps at the next
     * moveTo() from still.
     * @param motor Motor number
     * @param encoder Encoder of the motor's position
     * @param config Settings of the loop
     */
    static void attach(MotorNum_t motor, Encoder* encoder, const ClosedLoopConfig_t& config);

    /**
     * @brief Open the loop again: the motor is soft stopped if it was moving
     * @param motor Motor number
     */
    static void detach(MotorNum_t motor);

    /**
     * @brief Move to a position of the encoder. A new target while moving takes over.
     * @param motor Motor number
     * @param position Target in encoder counts
     */
    static void moveTo(MotorNum_t motor, int32_t position);

    /**
     * @brief State of the loop of a motor
     * @param motor Motor number
     * @return ClosedLoopStatus_t state, error, position, target, deviation, approaches
     */
    static ClosedLoopStatus_t getStatus(MotorNum_t motor);

    /**
     * @brief Take the oldest samples of the loop (one per period while moving)
     * @param motor Motor number
     * @param samples Where to copy them
     * @param count Room in samples
     * @return int Samples copied
     */
    static int readTrace(MotorNum_t motor, ClosedLoopSample_t* samples, int count);

    /**
     * @brief End the loop of a motor that another command takes (MotorStepper calls it first)
     * @param motor Motor number
     */
    static void stopped(MotorNum_t motor);
};
