#!/usr/bin/env python3
"""Build and run the desktop unit tests in tests/.

The tests cover component logic that is written without any ESPHome header (for
example components/pool_control/pool_core.cpp), so they build with a plain C++
compiler and GoogleTest, in seconds, with no ESPHome toolchain.

    python scripts/run_unit_tests.py                 # system compiler (CI, Linux, macOS)
    python scripts/run_unit_tests.py --zig           # compiler from the `ziglang` pip package
    python scripts/run_unit_tests.py -- -R Heater    # extra arguments go to ctest
    python scripts/run_unit_tests.py --components pool_control bed_sensor

On a machine with no C++ compiler (the usual state of a Windows box), everything
needed installs from PyPI into a virtualenv, with no system changes:

    pip install cmake ninja ziglang
    python scripts/run_unit_tests.py --zig

The build directory defaults to a folder in the system temp directory: this repo
may live on a network share, where builds are slow and cmd.exe cannot work.
"""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import sysconfig
import tempfile

REPO_ROOT = Path(__file__).resolve().parent.parent
TESTS_DIR = REPO_ROOT / "tests"


def find_tool(name):
    """Find a build tool on PATH or next to the running interpreter (a pip install)."""
    scripts = sysconfig.get_path("scripts")
    return shutil.which(name) or shutil.which(name, path=scripts)


def zig_wrappers(build_dir):
    """Write wrapper scripts that expose `python -m ziglang` as a compiler, ar and ranlib."""
    wrappers = {}
    windows = sys.platform == "win32"
    for tool in ("cc", "c++", "ar", "ranlib"):
        if windows:
            path = build_dir / f"zig-{tool}.cmd"
            path.write_text(
                f'@echo off\r\n"{sys.executable}" -m ziglang {tool} %*\r\n',
                encoding="utf-8",
            )
        else:
            path = build_dir / f"zig-{tool}"
            path.write_text(
                f'#!/bin/sh\nexec "{sys.executable}" -m ziglang {tool} "$@"\n',
                encoding="utf-8",
            )
            path.chmod(0o755)
        wrappers[tool] = path.as_posix()
    return wrappers


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=Path(tempfile.gettempdir()) / "esphome-devices-unit-tests",
        help="where to build (default: %(default)s)",
    )
    parser.add_argument(
        "--zig",
        action="store_true",
        help="compile with the `ziglang` pip package instead of the system compiler",
    )
    parser.add_argument(
        "--components",
        nargs="*",
        default=[],
        metavar="NAME",
        help="only build and run the tests of these components (default: all)",
    )
    parser.add_argument(
        "ctest_args", nargs="*", help="extra arguments for ctest, after `--`"
    )
    args = parser.parse_args()

    cmake = find_tool("cmake")
    ctest = find_tool("ctest")
    if cmake is None or ctest is None:
        print("cmake not found; install it, or `pip install cmake ninja`")
        return 1

    build_dir = args.build_dir.resolve()
    build_dir.mkdir(parents=True, exist_ok=True)

    configure = [
        cmake,
        "-S",
        str(TESTS_DIR),
        "-B",
        str(build_dir),
        # Always passed: the build directory remembers the last value
        f"-DTEST_COMPONENTS={';'.join(args.components)}",
    ]
    if (ninja := find_tool("ninja")) is not None:
        configure += ["-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={Path(ninja).as_posix()}"]
    if args.zig:
        wrappers = zig_wrappers(build_dir)
        configure += [
            # GoogleTest's own project() asks for a C compiler as well
            f"-DCMAKE_C_COMPILER={wrappers['cc']}",
            f"-DCMAKE_CXX_COMPILER={wrappers['c++']}",
            f"-DCMAKE_AR={wrappers['ar']}",
            f"-DCMAKE_RANLIB={wrappers['ranlib']}",
        ]

    steps = (
        configure,
        [cmake, "--build", str(build_dir)],
        [ctest, "--test-dir", str(build_dir), "--output-on-failure", *args.ctest_args],
    )
    for step in steps:
        if (result := subprocess.run(step, check=False).returncode) != 0:
            return result
    return 0


if __name__ == "__main__":
    sys.exit(main())
