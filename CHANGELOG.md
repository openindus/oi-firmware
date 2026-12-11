# 1.0.0

- Bug fixes on AnalogLs
- Delete Docs
- Middleware refactoring
- Update CI

# 1.1.0

- Update all mcu to esp32s3
- Add master/slave/control class
- Update examples
- Simplify bus protocol for shorter frames
- Flash slave board on bus
- Save module info in eFuse
- Add driver ADS114S08
- Add driver AD5413
- Add the possibility to initialize a slave board with a given 'SN'
- Add compatibility with Arduino 'Serial' library
- Add function to get digital output current

Board which are ready to use :
- OI-Core/OI-CoreLite
- OI-Discrete

# 1.2.0

- Refactor Middleware in API
- Add board init control
- Add Middleware and Module for OIMixed
- Add Middleware and Module for OIAnalogLS
- Add Middleware and Module for OIDc
- Add Middleware and Module for OIRelayHP
- Add Middleware and Module for OIStepper

Board which are ready to use :
- OI-Core/OI-CoreLite
- OI-Discrete
- OI-Mixed
- OIStepper
- OIRelayHP
- OIDc

# 1.3.0

### Features

- Compatibility with old boards (discrete-s2, stepper-s2).
- Fix SLIP packet frame sending errors

# 1.4.0

### Features

- Added the AnalogLS API

### Bugfix

- Solved interrupt crash on OI-Core
- Wrong init on Modbus RTU

# 1.5.0

### Features

- Architecture update for Linux ARM.
- Added Encoder API.
- Added function to protect stepper motor driver.
- Added stepper function to set absolute position.
- Added option to force start the application.
- Overloads discrete inputs/outputs functions.
- Added module function to get temperature.

### Bugfix

- Fixed analog-read error (CLI).
- Change the USB host slave select pin.
- Inversion oƒ relay numbers on RelayHP.

# 1.6.0

### Features

- Updated architecture.
- Added Modem (4G LTE) API.

# 1.6.1

### Features

- Updated Controller and  Master/Slave architecture.
- Added a function to reset slave modules when the master starts.
- Added functions to set/get advanced stepper motor parameter.

### Bugfix

- Fixed OI-Library compilation errors.

# 1.7.0

### Features

- Added CLI for advanced stepper motor parameters.
- Added reset function.
- Added function to get the supply voltage.
- Added handle error function.
- Set duty cycle in the range of 0-100%.
- Added function to attach flag interrupt.
- Added overcurrent threshold callback function.
- Added documentation for the API.
- Updated CI/CD to push the library, binaries, and documentation.

# 1.7.1

### Features

- API refactoring.
- Added function to syncronize the led state.
- Added function to register module event callback.
- Reset AnalogInputsLS sensor list when the Master starts.
- Added function to trigger the limit switch.

# 1.7.2

- Added Stepper motor CLI commands.
- Fix Stepper errors.
- Fix Library compilation error.

# 1.7.3

- Added stepper motor CLI commands on Master module
- Add clearStatus and modify getStatus on MotorStepper
- Fix a mistake in setNVSparam for stepper for compatibility

# 1.8.0

- Move Middleware components to API.
- Refactor Digital Inputs/Outputs API.
- Add CLI for Digital Inputs/Outputs, RS485, and CAN.
- Add functional tests for System, Digital I/O, RS485, and CAN.
- Update the System start sequence and add Main.cpp.
- Update README.md.

# v2.0.0

### Features

- Migration to ESP-IDF v5.5.0 and major architecture update.
- Improved RS485 interface and compatibility with OI-Extension modules.
- Full support for DC motor (DRV8873): current measurement, brake management, fault detection and handling, new CLI commands (getcurrent, getfault, clearfault, setmode, brake), usage examples and auto-test.

### Bugfixes

- RS485 interface fixes (examples, overload, MCP25625 HW reset).

### Documentation

- Complete documentation update: hardware guides, wiring diagrams, API, system functions documentation, Relay HP pinout, OIDc/MotorDc, stepper/encoder, and getting started guide.
- Added GIFs and tips for VSCode usage and extension module firmware update.

# v2.1.0

- Add OIDiscreteVE.

# v2.1.1

- Remplace old i2c driver in component drivers by new one
- Fix analog read bad adc unit for discreteve

# v2.2.0

### Features

- New Cloud API: automatic device provisioning, typed cloud variables, MQTT reconnection and OTA firmware update over the cloud.
- Added asynchronous homing for the DC motor PID control (`waitHoming()` and the `EVENT_MOTOR_DC_PID_HOMING_DONE` event).

### Bugfixes

- Fixed RS bus timeout errors: fragmented frames are now reassembled byte by byte and the UART RX timeout was increased to avoid needless task wakeups.
- Fixed a crash on module reset while a stepper wait task was running.
- Fixed a crash during OTA when the SPI bus is busy.
- Encoder: clean up the previous PCNT unit and channel before creating a new one.
- LED synchronization: reset the blink phase on sync so all modules stay aligned, and increased the LED sync task stack size.

### Documentation

- Added the Cloud API documentation and a Cloud example.

### Misc

- Cleaned up build scripts, sdkconfig files and obsolete files.
- Limited the number of concurrent jobs in the CI to avoid crashes.

# v2.2.1

### Bugfixes

- SC16IS750 (RS on the OI-Core): fixed a stack overflow in the RX task and the RX queue mutex misuse (`xTaskPriorityDisinherit` assert), which rebooted the Core after a few RS frames.
- SC16IS750: the RX task now empties the FIFO until no interrupt is left, so reception can no longer stop for good. Fixed the init order (the presence test no longer overwrites the trigger levels, TCR is written) and `send_break()`. The RX trigger level stays at 56.
- OI-Core: the SPI2 bus configuration (SD, Ethernet, USB host) left `isr_cpu_id` uninitialised.

### Misc

- The SC16IS750 driver is now under the MIT license: it is a port of Wim Huiskamp's mbed library.
- CI: binaries are published over SSH and kept as job artifacts, and the runner is cleaned at the end of each job.
- CI: `check:version` checks `version.txt` against the last tag and every reference to the version (README, component manifest, CHANGELOG; the minor version for the documentation).

# v2.3.0

### Breaking changes

- Modem (OI-Core): replaced the UART modem driver (SARA-R4, which did not work on this board) by a driver for the Telit LE910Q1-WW over native USB (`esp_modem_usb_dte` + PPP netif). `Core::modem` is now a static object: `core.modem.begin(apn)` (no APN: automatic, provided by the network), `end()`, `start()`, `stop()`, `setApn()`, `setPin()`, `getStatus()`, `waitConnected()`, `isConnected()`, `getRssi()`, `getNetif()`. SIM, registration and data connection errors are logged with their cause (no SIM, PIN required or refused, registration denied by the operator with the EMM cause, no data subscription). `connect()`, `disconnect()`, `getSignalQuality()` and `sendSMS()` are removed. A background task powers the modem on when needed, registers, opens PPP and reconnects by itself. After a failed attempt the radio is turned off for 30 s, doubled each time up to 15 min. With no SIM detected, the SIM interface is reset every 10 s (`AT+CFUN=0`), so a SIM inserted while powered is seen. AT commands are logged at debug level (`esp_log_level_set("Modem", ESP_LOG_DEBUG)`).
- OI-Core: removed `CORE_MODEM_UART`, `CORE_MODEM_PIN_TX` and `CORE_MODEM_PIN_RX` (GPIO19/20 are the native USB D-/D+). `Core::init()` now configures `CORE_MODEM_PIN_POWER_ON` as an output, low.

### Features

- AnalogLS: 4-wire RTD (PT100/PT1000). Give 4 AIns to `addSensor()`: `{EXC+, SENSE+, SENSE-, EXC-}`, e.g. `addSensor(RTD_PT100, {AIN_A_P, AIN_A_N, AIN_B_P, AIN_B_N})` with the two wires of one end on EANA1+/EANA1- and the two wires of the other end on EANA2+/EANA2-. The resistance is measured on the sense wires, without the cable resistance.

### Bugfixes

- RTClock: `setTime()` hung forever on a Sunday. `DateTime::dayOfWeek()` returns 0..6 (0 = Sunday) while the M41T62 expects 1..7, so the driver assert looped in `M41T62_assert_failed()`. Sunday is now written as 7.
- AnalogLS: the firmware of the module tested `OI_ANALOG_LS` instead of `CONFIG_OI_ANALOG_LS`, so `System::init()` never called `AnalogLS::init()` and the USB console prompt was not "AnalogLS".
- AnalogLS: `addSensor()` (module and master side) wrote past its 4-entry pin array when given more than 4 AIns. It now returns -1.
- AnalogLS (master side): `addSensor()` did not see a sensor refused by the module. The module sends -1 on one byte, the master read it as index 255 and created a sensor anyway. It now returns -1.
- RS (OI-Core): `read(buffer, size)` returned `size` even when fewer bytes were received, and `read()` returned an undefined value when nothing was received. `read(buffer, size)` now returns the number of bytes read, and `read()` returns -1 when nothing was received.

### Documentation

- AnalogLS: how to connect 2-wire, 3-wire and 4-wire RTDs (PT100/PT1000): terminal names (EANA1+ = `AIN_A_P`, ...), wiring drawings, how to choose, how many per module, troubleshooting.
- Added the 4G LTE modem documentation (OI-Core Full and MFF2): connection sequence, APN, SIM PIN, status, example and API. The OI-Core page and the Cloud example now refer to it.
- OI-Core page: the four versions (Ethernet, No 4G, Full, MFF2) and their features (USB Host, 4G modem with nano-SIM holder or eSIM).

### Misc

- `sdkconfig.ci.defaults.core`: `CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=1024`, the LE910Q1 configuration descriptor does not fit in the default 256 B.
- The documentation moved to the oi-docs repository. A release of the firmware triggers its publication (`latest/` and `vX.Y.Z/`), and `check:version` no longer checks it.

# v2.3.1

### Misc

- Claude Code: `CLAUDE.md` instead of `AGENTS.md`, rules per language in `.claude/rules/` (C, C++, ESP-IDF, Python, GitLab CI), and a `release` skill (`/release vX.Y.Z`) for the release workflow.
- Repository clean-up (#266): Python scripts in `tools/`, run with uv (`tools/build_examples.py` instead of `build_examples.sh`, `tools/check_version.py`). Module configurations in `configs/`. Tests in `tests/`, run with uv (`pyproject.toml` instead of the Makefile and `requirements.txt`). `Dockerfile`, `Makefile`, `toolchain.cmake` and `.clang-format` removed. CI comments in English.

# v2.3.2

### Bugfixes

- Stepper: `setMinSpeed()` wrote an uninitialized low speed optimization bit (LSPD_OPT) to the powerSTEP01. When set, the min speed of the profile is zero and `homing()` left its limit switch at 5 step/s, by jerks. It now keeps the bit as it is (#267).
- Stepper: the min speed was read from the STEP_MODE register instead of MIN_SPEED, so `getAdvancedParam(MIN_SPEED)` returned 0.95 step/s and `setAdvancedParam(MIN_SPEED_LSPD_OPT)` also wrote 0.95 step/s to the min speed (#192).

# v2.4.0

### Features

- Stepper: closed position loop on an encoder, run by the OI-Stepper itself every 5 ms (`MotorStepperClosedLoop`; from the master, `attachClosedLoop()`, `closedLoopMoveTo()`, `getClosedLoopStatus()`, `readClosedLoopTrace()`). The encoder is the position: the loop runs the motor at a speed that stops at the target (proportional near it down to a minimum speed, square root of the distance farther), always approaches in the direction of travel so that backlash does not count, and lets go of the motor once the target is reached within tolerance. It stops the motor and fails when the motor and the encoder disagree by more than a given deviation during an approach, or when it cannot settle within the tolerance. Any other motion command, a limit switch or a fault flag of the powerSTEP01 ends it.
- Encoder: `begin()` takes an optional `EncoderDecoding_t`: `ENCODER_X4` counts every edge of both channels, twice the resolution of the default `ENCODER_X2`.
- Bus: the master reads the ESP log of a module with `Master::readSlaveLog(id, buffer, size)` (new command `CMD_READ_LOG`). The module captures its log in a 4 KB buffer from the first request on (nothing before, no cost for modules never asked) and sends up to 1000 bytes per request, after a `[log: N bytes lost]` line when the buffer was full.

### Bugfixes

- Stepper: `MotorStepperCmd::setDeceleration()` sent the callback of the acceleration, so the master set the acceleration instead.
- Encoder: the PCNT channel was shared by every instance, so a second encoder replaced the channel of the first; each encoder now has its own. `begin()` called again created one more speed task each time.
- Encoder: `EncoderCmd::begin()` copied 4 bytes from the `int16_t` ppr into the frame.
- Encoder: `getPulses()` could be one revolution off when read as the counter wrapped at the ppr, and the speed was wrong above half a revolution per 100 ms; the PCNT driver now accumulates the wraps (`accum_count`).
