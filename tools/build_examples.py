#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = []
# ///
"""Build every example (*.cpp) of a directory with the firmware, for the OI-Core.

Each example is copied to main/main.cpp and built with configs/sdkconfig.ci.defaults.core.
main/main.cpp is restored at the end.

Usage: uv run tools/build_examples.py components/openindus/examples/
Run it in an ESP-IDF environment (export.sh, or the espressif/idf image of the CI).
"""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN = ROOT / "main" / "main.cpp"
CONFIG = ROOT / "configs" / "sdkconfig.ci.defaults.core"


def idf_command():
    """idf.py run by the Python of ESP-IDF: `uv run` puts its own Python first in PATH."""
    idf_path = os.environ.get("IDF_PATH")
    python_env = os.environ.get("IDF_PYTHON_ENV_PATH")
    if not idf_path or not python_env:
        sys.exit("Error: no ESP-IDF environment (IDF_PATH, IDF_PYTHON_ENV_PATH): source export.sh first")
    return [str(Path(python_env) / "bin" / "python"), str(Path(idf_path) / "tools" / "idf.py")]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("examples", type=Path, help="directory of the examples")
    examples = sorted(parser.parse_args().examples.resolve().rglob("*.cpp"))
    if not examples:
        sys.exit("Error: no example (*.cpp) found")

    idf = idf_command()
    original = MAIN.read_bytes()
    shutil.copyfile(CONFIG, ROOT / "sdkconfig")
    failed = []
    try:
        subprocess.run(idf + ["reconfigure"], cwd=ROOT, check=True)
        for example in examples:
            print("Build %s" % os.path.relpath(example), flush=True)
            shutil.copyfile(example, MAIN)
            if subprocess.run(idf + ["build"], cwd=ROOT).returncode != 0:
                failed.append(example)
    finally:
        MAIN.write_bytes(original)

    if failed:
        sys.exit("Error: build failed for %s" % ", ".join(os.path.relpath(f) for f in failed))
    print("All %d examples built successfully!" % len(examples))


if __name__ == "__main__":
    main()
