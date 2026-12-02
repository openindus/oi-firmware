# Functional tests

Tests of the firmware on the test bench described in `config.json`, with [pytest-embedded](https://docs.espressif.com/projects/pytest-embedded/).

## Setup

- [uv](https://docs.astral.sh/uv/): it installs the dependencies of `pyproject.toml` on the first run.
- The module under test on `/dev/ttyUSB0` at 115200 bauds (`addopts` in `pyproject.toml`).
- The CAN interface of the bench, at 500 kbit/s:

```bash
sudo ip link set can0 down
sudo ip link set can0 type can bitrate 500000
sudo ip link set can0 up
```

## Run

From `tests/`, one file at a time:

```bash
for test in test_system test_digital_io test_rs test_can; do uv run pytest $test.py; done
```

`--module-type` selects the module under test (`core` by default, or `discrete`): `uv run pytest test_digital_io.py --module-type discrete`.
