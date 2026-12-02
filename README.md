# OpenIndus Firmware

[![Version](https://img.shields.io/badge/version-2.3.1-blue.svg)]()
[![Framework](https://img.shields.io/badge/framework-ESP--IDF_V5.5-green.svg)](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/index.html)

Firmware and library of the [OpenIndus](https://openindus.com) modules, based on ESP-IDF (ESP32-S3) with an Arduino-compatible API.
The documentation of the modules and of the API is on [openindus.com/oi-content/doc](https://openindus.com/oi-content/doc/index.html).

## Modules

| Module | Configuration (`configs/`) | Role |
|--------|----------------------------|------|
| OI-Core / OI-CoreLite | `sdkconfig.ci.defaults.core` | Master: runs the user program |
| OI-Discrete | `sdkconfig.ci.defaults.discrete` | Slave |
| OI-DiscreteVE | `sdkconfig.ci.defaults.discreteve` | Slave |
| OI-Mixed | `sdkconfig.ci.defaults.mixed` | Slave |
| OI-Stepper | `sdkconfig.ci.defaults.stepper` | Slave |
| OI-RelayHP | `sdkconfig.ci.defaults.relayhp` | Slave |
| OI-RelayLP | `sdkconfig.ci.defaults.relaylp` | Slave |
| OI-AnalogLS | `sdkconfig.ci.defaults.analogls` | Slave |
| OI-DC | `sdkconfig.ci.defaults.dc` | Slave |

## Repository

| Path | Content |
|------|---------|
| `main/` | Entry point of the firmware (`main.cpp`) |
| `components/openindus/` | OpenIndus library: API, drivers and examples |
| `components/arduino/` | Arduino core and libraries |
| `configs/` | Configuration of each module firmware |
| `tools/` | Python scripts (uv) |
| `tests/` | Functional tests on the test bench, see [`tests/README.md`](tests/README.md) |
| `.claude/` | Claude Code rules and skills, see [`CLAUDE.md`](CLAUDE.md) |

## Requirements

- [ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/get-started/index.html), with its environment loaded (`source export.sh`)
- [uv](https://docs.astral.sh/uv/), for the Python scripts and the tests

## Build, flash and monitor

The firmware of a module, here the OI-Core:

```bash
cp configs/sdkconfig.ci.defaults.core sdkconfig
idf.py reconfigure build
idf.py -p /dev/ttyUSB0 flash monitor
```

`idf.py menuconfig` changes the configuration (menu *OpenIndus Configuration*: module, master or slave).

## Examples

`components/openindus/examples/` holds the examples of the library. To build all of them for the OI-Core:

```bash
uv run tools/build_examples.py components/openindus/examples/
```

## Tests

Functional tests on the test bench, with pytest-embedded: see [`tests/README.md`](tests/README.md).

## CI and release

The CI runs on merge requests into `develop` and `main`: version check (`uv run tools/check_version.py`), firmware of every module, examples. A tag `vX.Y.Z` on `main` also publishes the binaries, the library and the documentation on openindus.com.

`version.txt` holds the version of the next release, and `CHANGELOG.md` its changes. The release workflow is described in [`.claude/skills/release/SKILL.md`](.claude/skills/release/SKILL.md) (`/release vX.Y.Z` in Claude Code).
