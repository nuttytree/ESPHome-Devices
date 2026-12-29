"""Configuration and code generation tests for bed_sensor.

These run ESPHome's own validation and code generation on small configs, in process, so
they need the esphome package but no toolchain. The occupancy logic has its own C++ tests
next to this file.

Run with: pytest tests/components/bed_sensor

Named after the component because pytest, with no __init__.py in tests/, needs each test
file name to be unique.
"""

from collections.abc import Callable, Generator
from pathlib import Path
import textwrap

from esphome import final_validate
from esphome.__main__ import generate_cpp_contents
from esphome.config import Config, load_config
from esphome.core import CORE
import pytest

HERE = Path(__file__).parent
COMPONENTS = HERE.parents[2] / "components"

# What every generated config starts with. bed_sensor needs a real ADC sensor, which the
# host platform does not have, so this is an ESP8266 like the device that uses it. The
# outputs here are only there to be referred to by id.
BASE = f"""
esphome:
  name: bed-sensor-test
esp8266:
  board: nodemcuv2
external_components:
  - source:
      type: local
      path: {COMPONENTS.as_posix()}
    components: [bed_sensor]
logger:
output:
  - platform: gpio
    id: out_one
    pin: GPIO4
  - platform: gpio
    id: out_two
    pin: GPIO5
  - platform: gpio
    id: out_three
    pin: GPIO12
  - platform: gpio
    id: out_four
    pin: GPIO13
  - platform: esp8266_pwm
    id: dimmer
    pin: GPIO14
"""

# Comes after BASE in every config. A body that starts with list items adds sensors to it.
SENSORS = """
sensor:
  - platform: adc
    id: bed_adc
    pin: A0
    raw: true
    update_interval: never
  - platform: template
    id: not_an_adc
"""

HUB = """
bed_sensor:
  adc_sensor: bed_adc
  side_one:
    status_name: Alice
    output: out_one
  side_two:
    status_name: Bob
    output: out_two
"""


@pytest.fixture(autouse=True)
def reset_core() -> Generator[None]:
    """Leave nothing of one config behind for the next."""
    token = final_validate.full_config.set(Config())
    yield
    final_validate.full_config.reset(token)
    CORE.reset()


def _write(tmp_path: Path, body: str) -> Path:
    path = tmp_path / "test.yaml"
    path.write_text(BASE + SENSORS + textwrap.dedent(body), encoding="utf-8")
    return path


def _errors(path: Path) -> list[str]:
    CORE.config_path = path
    return [str(error) for error in load_config({}).errors]


@pytest.fixture
def errors(tmp_path: Path) -> Callable[[str], list[str]]:
    """Validate a config made of BASE, SENSORS and the given YAML, and return its errors."""
    return lambda body: _errors(_write(tmp_path, body))


@pytest.fixture
def generate() -> Callable[[Path], str]:
    """Validate a config file, generate its C++ and return the generated source."""

    def generator(path: Path) -> str:
        CORE.config_path = path
        config = load_config({})
        assert not config.errors, [str(error) for error in config.errors]
        CORE.config = config
        generate_cpp_contents(config)
        return CORE.cpp_global_section + CORE.cpp_main_section

    return generator


@pytest.fixture
def generate_body(
    tmp_path: Path, generate: Callable[[Path], str]
) -> Callable[[str], str]:
    """Like generate, for a config made of BASE, SENSORS and the given YAML."""
    return lambda body: generate(_write(tmp_path, body))


def _assert_invalid(found: list[str], expected: str) -> None:
    assert found, f"The config is valid, expected an error with '{expected}'"
    assert any(expected in error for error in found), found


def _hub_without(*lines: str) -> str:
    """HUB with the given lines removed."""
    kept = [line for line in HUB.splitlines() if line.strip() not in lines]
    return "\n".join(kept) + "\n"


# ── Configs that must validate and generate ──────────────────────────────────


def test_minimal_config(generate_body: Callable[[str], str]) -> None:
    main = generate_body(HUB)

    assert "bed_sensor::BedSensor()" in main
    assert "App.register_component_(bed_sensor_" in main
    assert "set_adc_sensor(bed_adc)" in main
    assert "set_side_one_output(out_one)" in main
    assert "set_side_two_output(out_two)" in main
    assert 'set_side_one_name("Alice")' in main
    assert 'set_side_two_name("Bob")' in main
    # Defaults
    assert 'set_someone_name("Someone")' in main
    assert "set_update_interval(2000)" in main
    # The combined status is built at codegen time
    assert 'set_combined_name("Alice and Bob")' in main
    # No entities were asked for
    for setter in (
        "_value_sensor(",
        "set_count_sensor(",
        "_binary_sensor(",
        "set_status_text_sensor(",
    ):
        assert setter not in main, setter


def test_full_config(generate: Callable[[Path], str]) -> None:
    main = generate(HERE / "config" / "full.yaml")

    assert "set_update_interval(5000)" in main
    assert 'set_someone_name("Somebody")' in main
    assert 'set_combined_name("Alice and Bob")' in main

    # Entities on each platform
    for setter in (
        "set_side_one_value_sensor(",
        "set_side_two_value_sensor(",
        "set_count_sensor(",
        "set_side_one_binary_sensor(",
        "set_side_two_binary_sensor(",
        "set_someone_binary_sensor(",
        "set_status_text_sensor(",
    ):
        assert setter in main, setter
    for name in (
        "Alice Value",
        "Bob Value",
        "Count",
        "Alice in Bed",
        "Bob in Bed",
        "Someone in Bed",
        "Status",
    ):
        assert f'"{name}"' in main, name

    # Entity defaults, as summarised in the comment after each configure_ call
    assert main.count("// category:diagnostic, icon:mdi:numeric") == 2
    assert main.count("// icon:mdi:counter") == 1
    assert main.count("// dc:occupancy, icon:mdi:bed") == 3
    assert 'ESPHOME_PSTR("Status"), ' in main
    assert main.count("set_accuracy_decimals(0)") == 3


def test_side_names_are_strings(generate_body: Callable[[str], str]) -> None:
    """A number as a status name is taken as text, not rejected."""
    main = generate_body(HUB.replace("status_name: Bob", "status_name: 2"))

    assert 'set_side_two_name("2")' in main
    assert 'set_combined_name("Alice and 2")' in main


def test_platforms_without_entities_are_valid(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        HUB
        + textwrap.dedent(
            """
            binary_sensor:
              - platform: bed_sensor
            text_sensor:
              - platform: bed_sensor
            """
        )
    )

    assert "_binary_sensor(" not in main
    assert "set_status_text_sensor(" not in main


@pytest.mark.xfail(
    strict=True,
    reason="bed_sensor has no MULTI_CONF, so only one hub is allowed, although its README "
    "documents bed_sensor_id for configs with more than one",
)
def test_two_hubs_with_explicit_ids(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        """
        bed_sensor:
          - id: bed_a
            adc_sensor: bed_adc
            side_one:
              status_name: A1
              output: out_one
            side_two:
              status_name: A2
              output: out_two
          - id: bed_b
            adc_sensor: bed_adc
            side_one:
              status_name: B1
              output: out_three
            side_two:
              status_name: B2
              output: out_four
        text_sensor:
          - platform: bed_sensor
            bed_sensor_id: bed_b
            status:
              name: B Status
        """
    )

    assert 'bed_a->set_combined_name("A1 and A2")' in main
    assert 'bed_b->set_combined_name("B1 and B2")' in main
    assert "bed_b->set_status_text_sensor(" in main
    assert "bed_a->set_status_text_sensor(" not in main


# ── Configs that must be rejected ────────────────────────────────────────────


@pytest.mark.parametrize(
    ("removed", "expected"),
    [
        ("adc_sensor: bed_adc", "adc_sensor"),
        ("status_name: Alice", "status_name"),
        ("output: out_two", "output"),
    ],
)
def test_required_keys(
    errors: Callable[[str], list[str]], removed: str, expected: str
) -> None:
    _assert_invalid(errors(_hub_without(removed)), expected)


@pytest.mark.parametrize("side", ["side_one", "side_two"])
def test_sides_are_required(errors: Callable[[str], list[str]], side: str) -> None:
    other = "side_two" if side == "side_one" else "side_one"
    other_name, other_output = (
        ("Bob", "out_two") if other == "side_two" else ("Alice", "out_one")
    )
    _assert_invalid(
        errors(
            f"""
            bed_sensor:
              adc_sensor: bed_adc
              {other}:
                status_name: {other_name}
                output: {other_output}
            """
        ),
        side,
    )


def test_adc_sensor_must_be_an_adc(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(
        errors(HUB.replace("adc_sensor: bed_adc", "adc_sensor: not_an_adc")),
        "not_an_adc",
    )


def test_unknown_adc_sensor(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(
        errors(HUB.replace("adc_sensor: bed_adc", "adc_sensor: missing")),
        "missing",
    )


def test_float_output_is_accepted(generate_body: Callable[[str], str]) -> None:
    """A float output is a binary output too, so it can power a side."""
    main = generate_body(HUB.replace("output: out_two", "output: dimmer"))

    assert "set_side_two_output(dimmer)" in main


def test_output_must_be_an_output(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(
        errors(HUB.replace("output: out_two", "output: bed_adc")), "bed_adc"
    )


def test_unknown_key(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(HUB + "  bogus: 1\n"), "bogus")


def test_unknown_side_key(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(
        errors(HUB.replace("    output: out_one", "    output: out_one\n    pin: 4")),
        "pin",
    )


def test_invalid_update_interval(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(HUB + "  update_interval: often\n"), "update_interval")


def test_platform_without_hub(errors: Callable[[str], list[str]]) -> None:
    found = errors(
        """
        text_sensor:
          - platform: bed_sensor
            status:
              name: Status
        """
    )
    assert found, "A bed_sensor platform without the hub must be rejected"


@pytest.mark.parametrize(
    ("platform", "key"),
    [
        ("sensor", "side_one"),
        ("binary_sensor", "count"),
        ("text_sensor", "side_one"),
    ],
)
def test_platform_rejects_other_platforms_keys(
    errors: Callable[[str], list[str]], platform: str, key: str
) -> None:
    entry = f"  - platform: bed_sensor\n    {key}:\n      name: Wrong\n"
    # The sensor list is still open at the end of SENSORS
    header = "" if platform == "sensor" else f"{platform}:\n"
    _assert_invalid(errors(header + entry + HUB), key)
