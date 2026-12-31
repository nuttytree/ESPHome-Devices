#!/usr/bin/env python3
"""Work out which components' tests and which device builds a change needs.

    python scripts/changed_components.py --base HEAD^1   # what changed since that commit
    python scripts/changed_components.py                 # every component

A file under components/<name>, tests/components/<name> or a tests/integration file
named after a component selects that component. A change to the shared test files (the
runners, the CMake project, the integration harness, the CI workflow) or to a file under
tests/ that belongs to no component selects every component: when in doubt, test.

The device builds in CI each cover one component. A change under devices/ or to the
files the builds share calls for all of them; otherwise only the builds of the components
whose own source changed are needed.

Prints the result, and under GitHub Actions also writes it to the job's outputs:

    components           the components to test, separated by spaces
    unit_tests           true if any of them has tests in tests/components
    host_tests           true if any of them has tests in tests/integration
    compile_all          true if every device build is needed
    compile_components   otherwise, the components whose device builds are needed
"""

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

REPO_ROOT = Path(__file__).resolve().parent.parent
UNIT_TESTS = "tests/components"
HOST_TESTS = "tests/integration"

# A change to any of these can break any component's tests
SHARED = frozenset(
    {
        ".github/workflows/ci.yml",
        "scripts/changed_components.py",
        "scripts/run_host_tests.py",
        "scripts/run_unit_tests.py",
    }
)
# A change to any of these, or to anything under devices/, can break any device build
COMPILE_SHARED = frozenset(
    {
        ".clang-tidy",
        ".github/workflows/ci.yml",
        ".github/workflows/matchers/clang-tidy.json",
        "scripts/changed_components.py",
        "scripts/clang_tidy.py",
        "scripts/generate_ci_secrets.py",
    }
)
# Component names reach a shell command in the workflow
NAME = re.compile(r"[a-z0-9_]+")


def all_components(root):
    """Every component folder, plus every folder of component tests."""
    names = set()
    for folder in ("components", UNIT_TESTS):
        if (root / folder).is_dir():
            names.update(
                path.name for path in (root / folder).iterdir() if path.is_dir()
            )
    return {name for name in names if NAME.fullmatch(name)}


def component_of_host_test(filename, components):
    """The component a file in tests/integration is named after, or None.

    test_pool_control.py, pool_control.yaml and pool_control_no_heater.yaml all belong
    to pool_control. The longest matching name wins.
    """
    stem = filename.rsplit(".", 1)[0].removeprefix("test_")
    matches = [c for c in components if stem == c or stem.startswith(f"{c}_")]
    return max(matches, key=len, default=None)


def select(changed, components):
    """The components whose tests the changed files call for."""
    selected = set()
    for path in changed:
        parts = path.split("/")
        if path in SHARED:
            return set(components)
        if parts[0] == "components" and len(parts) > 2:
            selected.add(parts[1])
        elif path.startswith(f"{UNIT_TESTS}/") and len(parts) > 3:
            selected.add(parts[2])
        elif path.startswith(f"{HOST_TESTS}/") and len(parts) == 3:
            if (owner := component_of_host_test(parts[2], components)) is None:
                return set(components)
            selected.add(owner)
        elif parts[0] == "tests":
            return set(components)
    # A deleted component has nothing left to test
    return selected & set(components)


def select_builds(changed, components):
    """Whether every device build is needed, and else the components whose builds are."""
    selected = set()
    for path in changed:
        parts = path.split("/")
        if path in COMPILE_SHARED or parts[0] == "devices":
            return True, set()
        if parts[0] == "components":
            if len(parts) < 3:
                return True, set()
            selected.add(parts[1])
    return False, selected & set(components)


def changed_files(base):
    result = subprocess.run(
        ["git", "diff", "--name-only", base, "HEAD"],
        cwd=REPO_ROOT,
        check=True,
        capture_output=True,
        text=True,
    )
    return result.stdout.split()


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--base", help="compare HEAD with this commit (default: every component)"
    )
    args = parser.parse_args()

    components = all_components(REPO_ROOT)
    compile_all, compile_components = True, set()
    if args.base:
        changed = changed_files(args.base)
        print("Changed files:", *changed, sep="\n  ")
        compile_all, compile_components = select_builds(changed, components)
        components = select(changed, components)

    names = sorted(components)
    outputs = {
        "components": " ".join(names),
        "unit_tests": any((REPO_ROOT / UNIT_TESTS / name).is_dir() for name in names),
        "host_tests": any(
            (REPO_ROOT / HOST_TESTS / f"test_{name}.py").is_file() for name in names
        ),
        "compile_all": compile_all,
        "compile_components": " ".join(sorted(compile_components)),
    }
    lines = [
        f"{key}={str(value).lower() if isinstance(value, bool) else value}"
        for key, value in outputs.items()
    ]
    print(*lines, sep="\n")
    if output_file := os.environ.get("GITHUB_OUTPUT"):
        with Path(output_file).open("a", encoding="utf-8") as file:
            file.write("\n".join(lines) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
