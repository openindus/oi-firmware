# OpenIndus Firmware

Firmware and library of the OpenIndus modules: ESP-IDF v5.5, ESP32-S3, C/C++ with an Arduino-compatible API.
Coding conventions are in [`.claude/rules/`](.claude/rules/) (C, C++, ESP-IDF, Python, GitLab CI).

## Layout

| Path | Content |
|------|---------|
| `main/` | Entry point of the firmware (`main.cpp`) |
| `components/openindus/` | OpenIndus library: API (`api/`: System, Module, Middleware), drivers (`drivers/`), examples (`examples/`) |
| `components/arduino/` | Arduino core and libraries (upstream code, do not change) |
| `configs/` | `sdkconfig.ci.defaults.<module>`: configuration of each module firmware |
| `tools/` | Python scripts, run with uv: `build_examples.py`, `check_version.py` |
| `tests/` | Functional tests on the test bench (pytest, uv), see [`tests/README.md`](tests/README.md) |

Supported modules: OI-Core/CoreLite (`core`), OI-Discrete (`discrete`), OI-DiscreteVE (`discreteve`), OI-Mixed (`mixed`), OI-Stepper (`stepper`), OI-RelayHP (`relayhp`), OI-RelayLP (`relaylp`), OI-AnalogLS (`analogls`), OI-DC (`dc`).

## Commands

```bash
# Firmware of a module (here the OI-Core), as the CI builds it
cp configs/sdkconfig.ci.defaults.core sdkconfig
idf.py reconfigure build
idf.py -p /dev/ttyUSB0 flash monitor

# Examples of the library, built for the OI-Core
uv run tools/build_examples.py components/openindus/examples/

# Version references (README badge, component manifest, CHANGELOG) against version.txt
uv run tools/check_version.py
```

ESP-IDF commands need its environment (`source export.sh`). Python always goes through uv (`uv run`, `uv add`): no `pip install`, no `requirements.txt`.

## Version

`version.txt` is the version of the next release, and must be newer than the last tag (`check:version` fails otherwise): the first merge request after a release bumps it, with the README badge, `components/openindus/idf_component.yml` and a `# vX.Y.Z` section in `CHANGELOG.md`. Every user-visible change gets an entry in that section.

## Documentation

The documentation is in the `openindus/oi-soft/oi-docs` repository, published on [openindus.com](https://openindus.com/oi-content/doc/index.html). It builds the API reference from the public headers of `components/openindus/api/` (its `doxygen/Doxyfile`), and its own examples with this firmware as an ESP-IDF project (`main/main.cpp`, `sdkconfig.defaults`): a new public class must be added to that Doxyfile, and an API change must update its examples.

## Release

Follow the `release` skill ([`.claude/skills/release/SKILL.md`](.claude/skills/release/SKILL.md), `/release vX.Y.Z` in Claude Code): a `release-vX.Y.Z` branch merged into `main`, `develop` rebased on `main`, then the tag `vX.Y.Z`, which publishes the binaries, the library and the documentation.

## References

- [ESP-IDF Programming Guide](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/index.html)
- [Arduino-ESP32 Documentation](https://docs.espressif.com/projects/arduino-esp32/en/latest/)
- [OpenIndus documentation](https://openindus.com/oi-content/doc/index.html)
