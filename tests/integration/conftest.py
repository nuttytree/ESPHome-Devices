"""Run a component's firmware as a program on this machine and drive it over the native API.

The unit tests next door cover the logic of a component with no ESPHome around it. These
tests cover the rest: the firmware is built for the host platform from a YAML file in this
folder, started as an ordinary process, and a test talks to it the way Home Assistant
would. Whatever the test wants to set (a flow switch, a temperature) is an entity of the
firmware, and so is whatever it wants to see (a relay).

The host platform builds on Linux and macOS only. Run the tests with
scripts/run_host_tests.py, which on Windows runs them in WSL.
"""

from __future__ import annotations

import asyncio
from collections.abc import Callable, Coroutine, Iterator
import contextlib
import math
import os
from pathlib import Path
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any

import pytest

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
FIXTURE_DIR = Path(__file__).resolve().parent

# Where the firmware is built. Kept between runs, so that only the first is a full build.
BUILD_DIR_ENV = "HOST_TEST_BUILD_DIR"

CONNECT_TIMEOUT = 30.0
STOP_TIMEOUT = 5.0
# A wait that is not given a timeout. The controller decides once a second, and the
# longest delay in a test firmware is a few seconds.
DEFAULT_TIMEOUT = 15.0
POLL_INTERVAL = 0.02
# How much of the log a failed wait shows
LOG_TAIL = 60

ANSI_ESCAPE = re.compile(r"\x1b\[[0-9;]*m")


def _free_port() -> int:
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def build_firmware(name: str) -> tuple[Path, int]:
    """Build tests/integration/<name>.yaml for the host. Returns the program and its API port."""
    build_dir = Path(
        os.environ.get(BUILD_DIR_ENV)
        or Path(tempfile.gettempdir()) / "esphome-host-tests"
    )
    work_dir = build_dir / name
    work_dir.mkdir(parents=True, exist_ok=True)
    config = work_dir / f"{name}.yaml"
    config.write_text(
        (FIXTURE_DIR / f"{name}.yaml").read_text(encoding="utf-8"), encoding="utf-8"
    )
    port = _free_port()
    # The components are the ones of this checkout, wherever the build happens
    command = [sys.executable, "-m", "esphome"]
    command += ["-s", "api_port", str(port)]
    command += ["-s", "components_path", str(REPO_ROOT / "components")]
    command += ["compile", str(config)]
    result = subprocess.run(
        command,
        cwd=work_dir,
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors="replace",
        check=False,
    )
    if result.returncode != 0:
        pytest.fail(
            f"esphome compile of {name}.yaml failed:\n{result.stdout[-8000:]}",
            pytrace=False,
        )
    device_name = re.search(
        r"^esphome:\s*\n\s+name:\s*(\S+)",
        config.read_text(encoding="utf-8"),
        re.MULTILINE,
    )
    assert device_name is not None, f"{name}.yaml has no esphome: name:"
    program = (
        work_dir
        / ".esphome"
        / "build"
        / device_name[1]
        / ".pioenvs"
        / device_name[1]
        / "program"
    )
    assert program.exists(), f"The build left no program at {program}"
    return program, port


class HostDevice:
    """A firmware running as a process, with its entities by name.

    The API client lives on an event loop in its own thread, so that tests are plain
    functions: every method here blocks until it is done.
    """

    def __init__(self, program: Path, port: int, prefs_dir: Path) -> None:
        self._program = program
        self._port = port
        self._prefs_dir = prefs_dir
        self._loop = asyncio.new_event_loop()
        self._thread = threading.Thread(target=self._loop.run_forever, daemon=True)
        self._thread.start()
        self._process: asyncio.subprocess.Process | None = None
        self._reader: asyncio.Task[None] | None = None
        self._client: Any = None
        self._keys: dict[str, int] = {}
        self._names: dict[int, str] = {}
        self._infos: dict[str, Any] = {}
        self._states: dict[str, Any] = {}
        #: Every state received since the last start, in order, as (name, value)
        self.events: list[tuple[str, Any]] = []
        self._event_times: list[float] = []
        #: Every log line since the first start
        self.log: list[str] = []

    # ── Process ──────────────────────────────────────────────────────────────

    def _run(self, coro: Coroutine[Any, Any, Any], timeout: float) -> Any:
        future = asyncio.run_coroutine_threadsafe(coro, self._loop)
        try:
            return future.result(timeout + 5.0)
        except TimeoutError:
            future.cancel()
            raise

    def start(self) -> None:
        """Start the firmware and wait until its entities have reported."""
        self._run(self._start(), CONNECT_TIMEOUT)

    def stop(self) -> None:
        """Stop the firmware the way a terminal's Ctrl+C does, which lets it shut down."""
        self._run(self._stop(), STOP_TIMEOUT * 2)

    def restart(self) -> None:
        """Stop and start again. What the firmware saved is still there."""
        self.stop()
        self.start()

    def close(self) -> None:
        with contextlib.suppress(Exception):
            self.stop()
        self._loop.call_soon_threadsafe(self._loop.stop)
        self._thread.join(timeout=5.0)

    async def _start(self) -> None:
        import pty  # pylint: disable=import-error  # not on Windows

        from aioesphomeapi import APIClient, APIConnectionError

        # The host logger writes line by line only to a terminal
        controller_fd, device_fd = pty.openpty()
        self._process = await asyncio.create_subprocess_exec(
            str(self._program),
            stdin=asyncio.subprocess.DEVNULL,
            stdout=device_fd,
            stderr=device_fd,
            start_new_session=True,
            env={**os.environ, "ESPHOME_PREFDIR": str(self._prefs_dir)},
        )
        os.close(device_fd)
        self._reader = asyncio.create_task(self._read_log(controller_fd))

        self._keys.clear()
        self._names.clear()
        self._infos.clear()
        self._states.clear()
        self.events.clear()
        self._event_times.clear()

        # The API server listens once the firmware's setup is done
        deadline = time.monotonic() + CONNECT_TIMEOUT
        while True:
            self._check_alive()
            try:
                _, writer = await asyncio.open_connection("127.0.0.1", self._port)
                writer.close()
                await writer.wait_closed()
                break
            except OSError as err:
                if time.monotonic() > deadline:
                    raise AssertionError(
                        f"Port {self._port} did not open: {err}\n{self._log_tail()}"
                    ) from err
                await asyncio.sleep(0.05)
        client = APIClient("127.0.0.1", self._port, None)
        try:
            await client.connect(login=True)
        except APIConnectionError as err:
            raise AssertionError(
                f"No API connection: {err}\n{self._log_tail()}"
            ) from err
        self._client = client

        entities, _ = await client.list_entities_services()
        for info in entities:
            assert info.name not in self._keys, f"Two entities are named {info.name}"
            self._keys[info.name] = info.key
            self._names[info.key] = info.name
            self._infos[info.name] = info
        client.subscribe_states(self._on_state)

    async def _read_log(self, controller_fd: int) -> None:
        reader = asyncio.StreamReader()
        with os.fdopen(controller_fd, "rb", 0) as controller:
            transport, _ = await self._loop.connect_read_pipe(
                lambda: asyncio.StreamReaderProtocol(reader), controller
            )
            try:
                while line := await reader.readline():
                    text = ANSI_ESCAPE.sub("", line.decode("utf8", "replace")).rstrip()
                    self.log.append(text)
            finally:
                transport.close()

    async def _stop(self) -> None:
        if self._client is not None:
            with contextlib.suppress(Exception):
                await self._client.disconnect()
            self._client = None
        process = self._process
        if process is not None and process.returncode is None:
            process.send_signal(signal.SIGINT)
            try:
                await asyncio.wait_for(process.wait(), STOP_TIMEOUT)
            except TimeoutError:
                process.kill()
                await process.wait()
        if self._reader is not None:
            # The log ends when the process has closed its end of the terminal
            with contextlib.suppress(asyncio.TimeoutError, OSError):
                await asyncio.wait_for(self._reader, 2.0)
            self._reader = None
        self._process = None

    def _check_alive(self) -> None:
        if self._process is not None and self._process.returncode is not None:
            raise AssertionError(
                f"The firmware exited with code {self._process.returncode}\n"
                f"{self._log_tail()}"
            )

    # ── States ───────────────────────────────────────────────────────────────

    def _on_state(self, state: Any) -> None:
        name = self._names.get(state.key)
        if name is None:
            return
        value = self._value(state)
        self._states[name] = value
        self.events.append((name, value))
        self._event_times.append(time.monotonic())

    @staticmethod
    def _value(state: Any) -> Any:
        """A state as a test wants to compare it: None while the entity has no state."""
        if type(state).__name__ == "ClimateState":
            return state
        if getattr(state, "missing_state", False):
            return None
        value = state.state
        if isinstance(value, float) and math.isnan(value):
            return None
        return value

    def state(self, name: str) -> Any:
        """The last state of an entity; None if it has none."""
        assert name in self._keys, f"No entity is named {name}"
        return self._states.get(name)

    def history(self, name: str) -> list[Any]:
        """Every state the entity has reported since the start, oldest first."""
        return [value for event_name, value in self.events if event_name == name]

    def when(self, name: str, value: Any) -> float:
        """When the entity last reported this state, in seconds on a clock that only runs forward."""
        for index in range(len(self.events) - 1, -1, -1):
            if self.events[index] == (name, value):
                return self._event_times[index]
        raise AssertionError(
            f"{name} has not been {value!r} (it has been {self.history(name)})"
        )

    def _log_tail(self) -> str:
        return "--- log ---\n" + "\n".join(self.log[-LOG_TAIL:])

    async def _wait(
        self, done: Callable[[], bool], timeout: float, describe: Callable[[], str]
    ) -> None:
        deadline = time.monotonic() + timeout
        while not done():
            self._check_alive()
            if time.monotonic() > deadline:
                raise AssertionError(
                    f"{describe()} after {timeout:g} s\n{self._log_tail()}"
                )
            await asyncio.sleep(POLL_INTERVAL)

    def wait_for(
        self,
        name: str,
        expected: Any,
        timeout: float = DEFAULT_TIMEOUT,
    ) -> Any:
        """Wait until an entity's state is `expected`, or satisfies it if it is a function."""
        assert name in self._keys, f"No entity is named {name}"

        def done() -> bool:
            if name not in self._states:
                return False
            value = self._states[name]
            return expected(value) if callable(expected) else value == expected

        def describe() -> str:
            wanted = "the wanted state" if callable(expected) else repr(expected)
            return (
                f"{name} is {self._states.get(name)!r} and not {wanted} "
                f"(it has been {self.history(name)[-8:]})"
            )

        self._run(self._wait(done, timeout, describe), timeout)
        return self._states[name]

    def wait_for_all(
        self, expected: dict[str, Any], timeout: float = DEFAULT_TIMEOUT
    ) -> None:
        """Wait until every entity in `expected` is in its state at the same time."""
        for name in expected:
            assert name in self._keys, f"No entity is named {name}"

        def differing() -> dict[str, Any]:
            return {
                name: self._states.get(name)
                for name, value in expected.items()
                if self._states.get(name) != value
            }

        self._run(
            self._wait(
                lambda: not differing(),
                timeout,
                lambda: f"Still not as expected: {differing()}",
            ),
            timeout,
        )

    def stays(self, name: str, expected: Any, duration: float) -> None:
        """Check that an entity is in a state now and does not leave it for `duration` seconds."""
        assert self.state(name) == expected, (
            f"{name} is {self.state(name)!r} and not {expected!r}\n{self._log_tail()}"
        )
        first = len(self.events)
        self.sleep(duration)
        changes = [value for event, value in self.events[first:] if event == name]
        assert all(value == expected for value in changes), (
            f"{name} left {expected!r} within {duration:g} s: {changes}\n"
            f"{self._log_tail()}"
        )

    def wait_for_log(self, pattern: str, timeout: float = DEFAULT_TIMEOUT) -> str:
        """Wait for a log line that contains the regular expression. Returns the line."""
        regex = re.compile(pattern)

        def find() -> str | None:
            return next((line for line in self.log if regex.search(line)), None)

        self._run(
            self._wait(
                lambda: find() is not None,
                timeout,
                lambda: f"No log line matches {pattern!r}",
            ),
            timeout,
        )
        line = find()
        assert line is not None
        return line

    def count_log(self, pattern: str) -> int:
        regex = re.compile(pattern)
        return sum(1 for line in self.log if regex.search(line))

    def sleep(self, seconds: float) -> None:
        """Let the firmware run. Fails if it exits meanwhile."""
        self._run(self._sleep(seconds), seconds)

    async def _sleep(self, seconds: float) -> None:
        await asyncio.sleep(seconds)
        self._check_alive()

    # ── Commands ─────────────────────────────────────────────────────────────

    def _send(self, method: str, name: str, *args: Any, **kwargs: Any) -> None:
        assert name in self._keys, f"No entity is named {name}"

        async def send() -> None:
            self._check_alive()
            getattr(self._client, method)(self._keys[name], *args, **kwargs)

        self._run(send(), 5.0)

    def turn_on(self, name: str) -> None:
        self._send("switch_command", name, True)

    def turn_off(self, name: str) -> None:
        self._send("switch_command", name, False)

    def select(self, name: str, option: str) -> None:
        assert option in self._infos[name].options, (
            f"{name} has no option {option}: {self._infos[name].options}"
        )
        self._send("select_command", name, option)

    def press(self, name: str) -> None:
        self._send("button_command", name)

    def set_number(self, name: str, value: float) -> None:
        self._send("number_command", name, value)

    def set_climate(
        self, name: str, *, heat: bool | None = None, target: float | None = None
    ) -> None:
        from aioesphomeapi import ClimateMode

        kwargs: dict[str, Any] = {}
        if heat is not None:
            kwargs["mode"] = ClimateMode.HEAT if heat else ClimateMode.OFF
        if target is not None:
            kwargs["target_temperature"] = target
        self._send("climate_command", name, **kwargs)


@pytest.fixture(scope="session")
def pool_control_firmware() -> tuple[Path, int]:
    return build_firmware("pool_control")


@pytest.fixture(scope="session")
def pool_control_no_heater_firmware() -> tuple[Path, int]:
    return build_firmware("pool_control_no_heater")


@pytest.fixture
def bare_pool(
    pool_control_no_heater_firmware: tuple[Path, int], tmp_path: Path
) -> Iterator[HostDevice]:
    """The firmware with one pump and nothing optional, started with nothing saved."""
    device = HostDevice(*pool_control_no_heater_firmware, tmp_path / "prefs")
    try:
        device.start()
        yield device
    finally:
        device.close()


@pytest.fixture
def pool(
    pool_control_firmware: tuple[Path, int], tmp_path: Path
) -> Iterator[HostDevice]:
    """The pool_control firmware, started with nothing saved."""
    device = HostDevice(*pool_control_firmware, tmp_path / "prefs")
    try:
        device.start()
        yield device
    finally:
        device.close()
