---
paths:
  - "**/*.py"
  - "**/pyproject.toml"
---

# Python

- Always uv: `uv run`, `uv add`, `uv lock`. No `pip install`, no `requirements.txt`, no virtualenv created by hand.
- Scripts go in `tools/`, with PEP 723 metadata (`# /// script`, `requires-python`, `dependencies`) and `uv run tools/<script>.py`. They work from any directory: paths relative to the repository root (`Path(__file__).resolve().parent.parent`).
- A script that calls `idf.py` runs it with the Python of ESP-IDF (`$IDF_PYTHON_ENV_PATH/bin/python $IDF_PATH/tools/idf.py`): `uv run` puts its own Python first in `PATH`.
- Tests go in `tests/` (pytest, pytest-embedded), their dependencies in `tests/pyproject.toml`, run with `uv run pytest` from `tests/`.
- Standard library first; a module docstring with the usage; error messages with `sys.exit("Error: ...")`.
