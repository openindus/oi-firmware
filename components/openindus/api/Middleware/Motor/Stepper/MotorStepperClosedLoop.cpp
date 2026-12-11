/**
 * @file MotorStepperClosedLoop.cpp
 * @brief Position control of a stepper motor on an encoder, run by the OI-Stepper itself
 * @author Georges de Massol (georges.massol@openindus.com)
 * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
 * @see https://openindus.com
 */

#include "MotorStepperClosedLoop.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include <algorithm>
#include <math.h>

static const char TAG[] = "MotorStepperClosedLoop";

static const TickType_t PERIOD = pdMS_TO_TICKS(5);
static const int HOLD_DEBOUNCE = 20;   // periods out of tolerance before holding starts a new approach
static const int MAX_MISSES = 5;       // approaches in a row ending out of tolerance before failing
static const int TRACE_SIZE = 256;

typedef struct {
    Encoder* encoder;
    ClosedLoopConfig_t config;
    ClosedLoopStatus_t status;
    float microstepsPerStep;
    int direction;           // of the running approach: 1 toward higher counts, -1 lower
    int outside;             // periods out of tolerance while holding
    int misses;              // approaches in a row that ended out of tolerance
    int32_t lowest;          // motor - encoder * stepsPerCount since moveTo(), microsteps
    int32_t highest;
    float speed;             // last speed asked to the powerSTEP01, full steps/s, signed; 0: stopped
    ClosedLoopSample_t trace[TRACE_SIZE];
    int traceStart;
    int traceCount;
} Loop_t;

static Loop_t _loops[MOTOR_MAX];
static SemaphoreHandle_t _lock = nullptr;
static TaskHandle_t _task = nullptr;

/* A motor number from the bus, checked before it indexes the loops */
static bool _valid(MotorNum_t motor)
{
    return (unsigned)motor < (unsigned)MOTOR_MAX;
}

/* The speed that stops at the target at the given deceleration, proportional to the error near it,
   between the slowest and the fastest approach */
static float _approachSpeed(const ClosedLoopConfig_t& c, float error)
{
    float linear = c.acceleration / (c.gain * c.gain);
    float speed = (error <= linear) ? c.gain * error : sqrtf(2.0f * c.acceleration * (error - linear / 2.0f));
    return std::min(std::max(speed, c.minSpeed), c.maxSpeed);
}

static void _run(MotorNum_t motor, Loop_t& loop, float countsPerSecond)
{
    /* Not MotorStepper::run(), which takes the motor back from the loop */
    float speed = countsPerSecond * loop.config.stepsPerCount / loop.microstepsPerStep;
    if (speed != loop.speed) {
        PS01_Cmd_Run(motor, (motorDir_t)((speed >= 0) ? FORWARD : REVERSE), PS01_Speed_Steps_s_to_RegVal(fabsf(speed)));
        loop.speed = speed;
    }
}

static void _halt(MotorNum_t motor, Loop_t& loop)
{
    PS01_Cmd_HardStop(motor);
    loop.speed = 0;
}

/* The flags after which the powerSTEP01 must not be driven: the master reads and handles them */
static bool _faulted(MotorStepperStatus_t s)
{
    return !s.uvlo || !s.ocd || s.th_status >= 2 || !s.stall_a || !s.stall_b;
}

static void _approach(Loop_t& loop, int32_t error)
{
    if (error == 0) {
        loop.status.state = CLOSED_LOOP_HOLDING;
        loop.outside = 0;
        return;
    }
    loop.direction = (error > 0) ? 1 : -1;
    loop.status.approaches++;
    loop.status.state = CLOSED_LOOP_MOVING;
}

static void _record(Loop_t& loop, int32_t motorSteps, float countsPerSecond)
{
    int index = (loop.traceStart + loop.traceCount) % TRACE_SIZE;
    loop.trace[index] = {(uint32_t)(esp_timer_get_time() / 1000), loop.status.position, motorSteps, countsPerSecond};
    if (loop.traceCount < TRACE_SIZE) {
        loop.traceCount++;
    } else {
        loop.traceStart = (loop.traceStart + 1) % TRACE_SIZE;  // the oldest is lost
    }
}

static void _step(MotorNum_t motor, Loop_t& loop)
{
    ClosedLoopStatus_t& s = loop.status;
    int32_t previous = s.position;
    s.position = loop.encoder->getPulses();
    int32_t motorSteps = PS01_Param_GetAbsPos(motor);
    int32_t deviation = motorSteps - (int32_t)lroundf(s.position * loop.config.stepsPerCount);
    loop.lowest = std::min(loop.lowest, deviation);
    loop.highest = std::max(loop.highest, deviation);
    s.deviation = loop.highest - loop.lowest;
    if (s.state != CLOSED_LOOP_MOVING && s.state != CLOSED_LOOP_HOLDING) {
        return;
    }
    if (_faulted(MotorStepper::getStatus(motor))) {
        s.state = CLOSED_LOOP_IDLE;
        loop.speed = 0;
        return;
    }
    if (s.deviation > loop.config.maxDeviation) {
        _halt(motor, loop);
        s.state = CLOSED_LOOP_FAILED;
        s.error = CLOSED_LOOP_ERROR_DEVIATION;
        ESP_LOGW(TAG, "MOTOR_%d: motor and encoder disagree by %ld microsteps", motor + 1, (long)s.deviation);
        return;
    }
    int32_t error = s.target - s.position;
    if (s.state == CLOSED_LOOP_HOLDING) {
        loop.outside = (abs(error) > loop.config.tolerance) ? loop.outside + 1 : 0;
        if (loop.outside < HOLD_DEBOUNCE) {
            if (s.position != previous) {
                _record(loop, motorSteps, 0);
            }
            return;
        }
        _approach(loop, error);
    }
    if (error * loop.direction <= 0) {  // reached or passed
        _halt(motor, loop);
        _record(loop, motorSteps, 0);
        loop.misses = (abs(error) <= loop.config.tolerance) ? 0 : loop.misses + 1;
        if (loop.misses == 0) {
            s.state = CLOSED_LOOP_HOLDING;
            loop.outside = 0;
        } else if (loop.misses >= MAX_MISSES) {
            s.state = CLOSED_LOOP_FAILED;
            s.error = CLOSED_LOOP_ERROR_NOT_SETTLED;
        } else {
            _approach(loop, error);
        }
        return;
    }
    float speed = loop.direction * _approachSpeed(loop.config, (float)abs(error));
    _run(motor, loop, speed);
    _record(loop, motorSteps, speed);
}

static void _loopTask(void* arg)
{
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        vTaskDelayUntil(&wake, PERIOD);
        xSemaphoreTake(_lock, portMAX_DELAY);
        for (int motor = 0; motor < MOTOR_MAX; motor++) {
            if (_loops[motor].encoder != nullptr) {
                _step((MotorNum_t)motor, _loops[motor]);
            }
        }
        xSemaphoreGive(_lock);
    }
}

void MotorStepperClosedLoop::attach(MotorNum_t motor, Encoder* encoder, const ClosedLoopConfig_t& config)
{
    if (!_valid(motor) || encoder == nullptr) {
        ESP_LOGE(TAG, "MOTOR_%d: no encoder to close the loop on", motor + 1);
        return;
    }
    if (_lock == nullptr) {
        _lock = xSemaphoreCreateMutex();
        xTaskCreate(_loopTask, "Closed loop", 3072, nullptr, 8, &_task);
    }
    xSemaphoreTake(_lock, portMAX_DELAY);
    Loop_t& loop = _loops[motor];
    if (loop.encoder != encoder) {
        loop = {};
        loop.encoder = encoder;
        loop.status.state = CLOSED_LOOP_IDLE;
        loop.status.position = encoder->getPulses();
        loop.status.target = loop.status.position;
        loop.lowest = INT32_MAX;
        loop.highest = INT32_MIN;
    }
    loop.config = config;
    loop.microstepsPerStep = (float)(1 << (PS01_Cmd_GetParam(motor, POWERSTEP01_STEP_MODE) & 0x07));
    xSemaphoreGive(_lock);
}

void MotorStepperClosedLoop::detach(MotorNum_t motor)
{
    if (_lock == nullptr || !_valid(motor)) {
        return;
    }
    xSemaphoreTake(_lock, portMAX_DELAY);
    if (_loops[motor].status.state == CLOSED_LOOP_MOVING) {
        PS01_Cmd_SoftStop(motor);
    }
    _loops[motor].encoder = nullptr;
    _loops[motor].status.state = CLOSED_LOOP_OFF;
    xSemaphoreGive(_lock);
}

void MotorStepperClosedLoop::moveTo(MotorNum_t motor, int32_t position)
{
    if (_lock == nullptr || !_valid(motor) || _loops[motor].encoder == nullptr) {
        ESP_LOGE(TAG, "MOTOR_%d: attach an encoder before moveTo()", motor + 1);
        return;
    }
    xSemaphoreTake(_lock, portMAX_DELAY);
    Loop_t& loop = _loops[motor];
    ClosedLoopStatus_t& s = loop.status;
    if (s.state != CLOSED_LOOP_MOVING) {
        /* The powerSTEP01 takes its ramps and limits only while still */
        float stepsPerCount = fabsf(loop.config.stepsPerCount) / loop.microstepsPerStep;
        MotorStepper::setAcceleration(motor, loop.config.acceleration * stepsPerCount);
        MotorStepper::setDeceleration(motor, 2.0f * loop.config.acceleration * stepsPerCount);
        MotorStepper::setMaxSpeed(motor, 1.1f * loop.config.maxSpeed * stepsPerCount);
        MotorStepper::setMinSpeed(motor, 0);
        loop.speed = 0;
    }
    s.target = position;
    s.error = CLOSED_LOOP_ERROR_NONE;
    s.approaches = 0;
    loop.misses = 0;
    loop.lowest = INT32_MAX;
    loop.highest = INT32_MIN;
    _approach(loop, position - loop.encoder->getPulses());
    xSemaphoreGive(_lock);
}

ClosedLoopStatus_t MotorStepperClosedLoop::getStatus(MotorNum_t motor)
{
    if (_lock == nullptr || !_valid(motor)) {
        return ClosedLoopStatus_t{};
    }
    xSemaphoreTake(_lock, portMAX_DELAY);
    ClosedLoopStatus_t status = _loops[motor].status;
    xSemaphoreGive(_lock);
    return status;
}

int MotorStepperClosedLoop::readTrace(MotorNum_t motor, ClosedLoopSample_t* samples, int count)
{
    if (_lock == nullptr || !_valid(motor)) {
        return 0;
    }
    xSemaphoreTake(_lock, portMAX_DELAY);
    Loop_t& loop = _loops[motor];
    int taken = std::min(count, loop.traceCount);
    for (int i = 0; i < taken; i++) {
        samples[i] = loop.trace[(loop.traceStart + i) % TRACE_SIZE];
    }
    loop.traceStart = (loop.traceStart + taken) % TRACE_SIZE;
    loop.traceCount -= taken;
    xSemaphoreGive(_lock);
    return taken;
}

void MotorStepperClosedLoop::stopped(MotorNum_t motor)
{
    if (_lock == nullptr || !_valid(motor)) {
        return;
    }
    xSemaphoreTake(_lock, portMAX_DELAY);
    ClosedLoopStatus_t& s = _loops[motor].status;
    if (s.state == CLOSED_LOOP_MOVING || s.state == CLOSED_LOOP_HOLDING) {
        s.state = CLOSED_LOOP_IDLE;
    }
    _loops[motor].speed = 0;
    xSemaphoreGive(_lock);
}
