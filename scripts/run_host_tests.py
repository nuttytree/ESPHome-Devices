#!/usr/bin/env python3
"""Run the host tests in tests/integration.

The tests build a component's firmware for the host platform, run it as a program and
drive it over the native API (see tests/integration/conftest.py). The host platform
builds on Linux and macOS only.

    python scripts/run_host_tests.py                  # Linux, macOS, CI
    python scripts/run_host_tests.py --zig            # compiler from the `ziglang` pip package
    python scripts/run_host_tests.py -- -k heater -x  # extra arguments go to pytest
    python scripts/run_host_tests.py --components pool_control

On Linux and macOS this needs `pip install esphome pytest`, and a C++ compiler or
`pip install ziglang` with --zig.

On Windows the tests run in WSL, in the default distribution. Nothing has to be installed
there and no sudo is needed: the first run downloads `uv` from its GitHub releases and
uses it to put Python, ESPHome, pytest and zig in one folder, ~/esphome-host-tests. Every
run copies components/ and tests/integration there first, because WSL cannot see a
network share. Delete the folder to start over or to get rid of it.

    python scripts/run_host_tests.py                      # ESPHome as first installed
    python scripts/run_host_tests.py --esphome 2026.12.3  # install this ESPHome version
"""

import argparse
import io
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tarfile
import tempfile

REPO_ROOT = Path(__file__).resolve().parent.parent
TESTS = "tests/integration"
# What the WSL run needs from this checkout
WSL_COPIED = ("components", TESTS)
# In the WSL user's home
WSL_FOLDER = "esphome-host-tests"
UV_URL = "https://github.com/astral-sh/uv/releases/latest/download/uv-x86_64-unknown-linux-gnu.tar.gz"

WSL_SCRIPT = """\
set -e
D="$HOME/{folder}"
cd "$D"
export UV_PYTHON_INSTALL_DIR="$D/python" UV_CACHE_DIR="$D/uv-cache"
if [ ! -x uv/uv ]; then
  echo "Downloading uv to $D/uv"
  mkdir -p uv
  curl -fsSL {uv_url} | tar xz -C uv --strip-components=1
fi
if [ ! -x venv/bin/python ]; then
  uv/uv venv --quiet --python 3.12 venv
fi
if [ ! -x venv/bin/esphome ] || [ -n {esphome} ]; then
  uv/uv pip install --quiet --python venv/bin/python esphome{pin} pytest ziglang
fi
mkdir -p bin
for tool in cc c++; do
  printf '#!/bin/sh\\nexec "%s" -m ziglang %s "$@"\\n' "$D/venv/bin/python" "$tool" > "bin/zig-$tool"
  chmod +x "bin/zig-$tool"
done
venv/bin/esphome version
cd repo
CC="$D/bin/zig-cc" CXX="$D/bin/zig-c++" HOST_TEST_BUILD_DIR="$D/build" \\
  exec "$D/venv/bin/python" -m pytest {tests} {pytest_args}
"""


def zig_compilers(directory):
    """Write scripts that run `python -m ziglang` as a C and a C++ compiler."""
    compilers = {}
    for variable, tool in (("CC", "cc"), ("CXX", "c++")):
        path = directory / f"zig-{tool}"
        path.write_text(
            f'#!/bin/sh\nexec "{sys.executable}" -m ziglang {tool} "$@"\n',
            encoding="utf-8",
        )
        path.chmod(0o755)
        compilers[variable] = str(path)
    return compilers


def test_paths(components):
    """The test files of the components, or the whole folder for no components.

    None if none of the components has host tests.
    """
    if not components:
        return [TESTS]
    paths = [f"{TESTS}/test_{component}.py" for component in components]
    return [path for path in paths if (REPO_ROOT / path).is_file()] or None


def run_here(args):
    env = os.environ.copy()
    if args.zig:
        directory = Path(tempfile.gettempdir()) / "esphome-host-tests"
        directory.mkdir(parents=True, exist_ok=True)
        env.update(zig_compilers(directory))
    command = [sys.executable, "-m", "pytest", *args.paths, *args.pytest_args]
    return subprocess.run(command, cwd=REPO_ROOT, env=env, check=False).returncode


def checkout_archive():
    """The files the tests need, as a tar archive."""
    buffer = io.BytesIO()

    def wanted(info):
        return None if "__pycache__" in info.name.split("/") else info

    with tarfile.open(fileobj=buffer, mode="w") as archive:
        for path in WSL_COPIED:
            archive.add(REPO_ROOT / path, arcname=path, filter=wanted)
    return buffer.getvalue()


def run_in_wsl(args):
    # wsl.exe cannot start in a network share, which is where this checkout may be
    cwd = tempfile.gettempdir()
    wsl = ["wsl.exe", "-e", "bash"]

    unpack = f"mkdir -p $HOME/{WSL_FOLDER} && cd $HOME/{WSL_FOLDER} && rm -rf repo && mkdir repo && tar -xf - -C repo"
    subprocess.run([*wsl, "-c", unpack], input=checkout_archive(), cwd=cwd, check=True)

    script = WSL_SCRIPT.format(
        folder=WSL_FOLDER,
        uv_url=UV_URL,
        esphome=shlex.quote(args.esphome or ""),
        pin=f"=={args.esphome}" if args.esphome else "",
        tests=shlex.join(args.paths),
        pytest_args=shlex.join(args.pytest_args),
    )
    # The script goes in on stdin: quoting it for wsl.exe is not worth getting wrong
    return subprocess.run(
        [*wsl, "-s"], input=script.encode("utf-8"), cwd=cwd, check=False
    ).returncode


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--zig",
        action="store_true",
        help="build with the compiler from the ziglang pip package (WSL always does)",
    )
    parser.add_argument(
        "--esphome",
        metavar="VERSION",
        help="Windows only: the ESPHome version to install in the WSL folder",
    )
    parser.add_argument(
        "--components",
        nargs="*",
        default=[],
        metavar="NAME",
        help="only run the host tests of these components (default: all)",
    )
    parser.add_argument(
        "pytest_args", nargs="*", help="arguments for pytest, after a --"
    )
    args = parser.parse_args()
    args.paths = test_paths(args.components)
    if args.paths is None:
        print("None of these components has host tests")
        return 0
    return run_in_wsl(args) if sys.platform == "win32" else run_here(args)


if __name__ == "__main__":
    sys.exit(main())
