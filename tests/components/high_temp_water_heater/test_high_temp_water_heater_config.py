"""Configuration and code generation tests for high_temp_water_heater.

These run ESPHome's own validation and code generation on small configs, in process, so
they need the esphome package but no toolchain. The control logic has its own C++ tests
next to this file.

Run with: pytest tests/components/high_temp_water_heater
"""

from collections.abc import Callable, Generator
from pathlib import Path
import re
import textwrap

from esphome import final_validate
from esphome.__main__ import generate_cpp_contents
from esphome.config import Config, load_config
from esphome.core import CORE
import pytest

HERE = Path(__file__).parent
COMPONENTS = HERE.parents[2] / "components"

# What every generated config starts with. The entities here are only there to be
# referred to by id.
BASE = f"""
esphome:
  name: high-temp-water-heater-test
host:
external_components:
  - source:
      type: local
      path: {COMPONENTS.as_posix()}
    components: [high_temp_water_heater]
logger:
sensor:
  - platform: template
    id: tank_temp
    unit_of_measurement: "°F"
"""

SOURCE = """
  - platform: template
    id: source_heater
    name: Source
    supported_modes: ["OFF", "ECO", "PERFORMANCE"]
"""


def _heater(**options: str) -> str:
    """A water_heater block with the source heater and one high_temp_water_heater."""
    settings = {
        "name": '"High Temp"',
        "id": "high_temp",
        "source_water_heater": "source_heater",
        "dead_band": '"5 °F"',
        "over_run": '"0 °F"',
    }
    settings.update(options)
    lines = "".join(
        f"    {key}: {value}\n" for key, value in settings.items() if value is not None
    )
    return "water_heater:" + SOURCE + "  - platform: high_temp_water_heater\n" + lines


@pytest.fixture(autouse=True)
def reset_core() -> Generator[None]:
    """Leave nothing of one config behind for the next."""
    token = final_validate.full_config.set(Config())
    yield
    final_validate.full_config.reset(token)
    CORE.reset()


def _write(tmp_path: Path, body: str) -> Path:
    path = tmp_path / "test.yaml"
    path.write_text(BASE + textwrap.dedent(body), encoding="utf-8")
    return path


def _errors(path: Path) -> list[str]:
    # A test may validate more than one config
    CORE.reset()
    CORE.config_path = path
    return [str(error) for error in load_config({}).errors]


@pytest.fixture
def errors(tmp_path: Path) -> Callable[..., list[str]]:
    """Validate a config made of BASE and a heater with the given options; return its errors."""
    return lambda **options: _errors(_write(tmp_path, _heater(**options)))


@pytest.fixture
def generate(tmp_path: Path) -> Callable[..., str]:
    """Validate a config made of BASE and a heater with the given options; return its C++."""

    def generator(**options: str) -> str:
        CORE.config_path = _write(tmp_path, _heater(**options))
        config = load_config({})
        assert not config.errors, [str(error) for error in config.errors]
        CORE.config = config
        generate_cpp_contents(config)
        return CORE.cpp_global_section + CORE.cpp_main_section

    return generator


def _assert_invalid(found: list[str], expected: str) -> None:
    assert found, f"The config is valid, expected an error with '{expected}'"
    assert any(expected in error for error in found), found


def _float_arg(main: str, setter: str) -> float:
    """The float literal passed to high_temp->setter(...) in the generated code."""
    match = re.search(rf"high_temp->{setter}\((-?[0-9.e+-]+)f?\)", main)
    assert match is not None, f"{setter} not found"
    return float(match[1])


def _f_to_c(fahrenheit: float) -> float:
    return (fahrenheit - 32.0) / 1.8


# ── Configs that must validate and generate ──────────────────────────────────


def test_minimal_config(generate: Callable[..., str]) -> None:
    main = generate()

    assert "high_temp->set_source_water_heater(source_heater)" in main
    assert "App.register_component" in main or "register_component(high_temp)" in main
    # Nothing optional is wired up
    assert "set_temperature_sensor(" not in main
    assert "set_temperature_sensor_offset(" not in main
    # Defaults: 110 °F to 150 °F in 1-degree steps
    assert _float_arg(main, "set_min_temperature") == pytest.approx(_f_to_c(110))
    assert _float_arg(main, "set_max_temperature") == pytest.approx(_f_to_c(150))
    assert _float_arg(main, "set_target_temperature_step") == pytest.approx(1.0)
    # Deltas are converted from °F to °C
    assert _float_arg(main, "set_dead_band") == pytest.approx(5 / 1.8)
    assert _float_arg(main, "set_over_run") == pytest.approx(0.0)


def test_full_config(generate: Callable[..., str]) -> None:
    """The settings the water-heater device uses."""
    main = generate(
        temperature_sensor="tank_temp",
        temperature_sensor_offset='"10 °F"',
        min_temperature='"110 °F"',
        max_temperature='"150 °F"',
        target_temperature_step="1.0",
    )

    assert "high_temp->set_temperature_sensor(tank_temp)" in main
    assert _float_arg(main, "set_temperature_sensor_offset") == pytest.approx(10 / 1.8)
    assert _float_arg(main, "set_min_temperature") == pytest.approx(_f_to_c(110))
    assert _float_arg(main, "set_max_temperature") == pytest.approx(_f_to_c(150))


def test_celsius_values(generate: Callable[..., str]) -> None:
    main = generate(
        dead_band='"2 °C"',
        over_run='"1.5 °C"',
        min_temperature='"35 °C"',
        max_temperature='"70 °C"',
        target_temperature_step="0.5",
    )

    assert _float_arg(main, "set_dead_band") == pytest.approx(2.0)
    assert _float_arg(main, "set_over_run") == pytest.approx(1.5)
    assert _float_arg(main, "set_min_temperature") == pytest.approx(35.0)
    assert _float_arg(main, "set_max_temperature") == pytest.approx(70.0)
    assert _float_arg(main, "set_target_temperature_step") == pytest.approx(0.5)


def test_bare_numbers_are_celsius(generate: Callable[..., str]) -> None:
    main = generate(dead_band="3", over_run="1", min_temperature="40")

    assert _float_arg(main, "set_dead_band") == pytest.approx(3.0)
    assert _float_arg(main, "set_over_run") == pytest.approx(1.0)
    assert _float_arg(main, "set_min_temperature") == pytest.approx(40.0)


@pytest.mark.parametrize(
    ("key", "value"),
    [
        ("min_temperature", '"30 °C"'),
        ("min_temperature", '"50 °C"'),
        ("max_temperature", '"55 °C"'),
        ("max_temperature", '"75 °C"'),
        ("target_temperature_step", "0.5"),
        ("target_temperature_step", "2.0"),
        ("dead_band", '"20 °C"'),
        ("temperature_sensor_offset", '"0 °C"'),
        ("temperature_sensor_offset", '"20 °C"'),
    ],
)
def test_range_limits_accepted(
    errors: Callable[..., list[str]], key: str, value: str
) -> None:
    options = {key: value}
    if key == "temperature_sensor_offset":
        options["temperature_sensor"] = "tank_temp"
    assert errors(**options) == []


def test_minimum_gap_accepted(errors: Callable[..., list[str]]) -> None:
    assert errors(min_temperature='"45 °C"', max_temperature='"50 °C"') == []


def test_dead_band_and_over_run_sum_accepted(errors: Callable[..., list[str]]) -> None:
    assert errors(dead_band='"0.25 °C"', over_run='"0.25 °C"') == []
    assert errors(dead_band='"0 °C"', over_run='"0.5 °C"') == []


# ── Configs that must be rejected ────────────────────────────────────────────


@pytest.mark.parametrize("key", ["source_water_heater", "dead_band", "over_run"])
def test_required_keys(errors: Callable[..., list[str]], key: str) -> None:
    _assert_invalid(
        errors(**{key: None}),
        f"required key not provided @ data['water_heater'][1]['{key}']",
    )


def test_offset_required_with_sensor(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(
        errors(temperature_sensor="tank_temp"),
        "temperature_sensor_offset is required when temperature_sensor is set",
    )


@pytest.mark.parametrize(
    ("key", "value"),
    [
        ("min_temperature", '"29.9 °C"'),
        ("min_temperature", '"50.1 °C"'),
        ("max_temperature", '"44.9 °C"'),
        ("max_temperature", '"75.1 °C"'),
        ("target_temperature_step", "0.4"),
        ("target_temperature_step", "2.1"),
        ("dead_band", '"-1 °C"'),
        ("dead_band", '"20.1 °C"'),
        ("over_run", '"-1 °C"'),
        ("over_run", '"20.1 °C"'),
        ("temperature_sensor_offset", '"-1 °C"'),
        ("temperature_sensor_offset", '"20.1 °C"'),
    ],
)
def test_out_of_range(errors: Callable[..., list[str]], key: str, value: str) -> None:
    options = {key: value}
    if key == "temperature_sensor_offset":
        options["temperature_sensor"] = "tank_temp"
    found = errors(**options)
    assert found, f"{key}: {value} is valid"
    assert any(word in error for error in found for word in ("must be", "range")), found


def test_max_too_close_to_min(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(
        errors(min_temperature='"46 °C"', max_temperature='"50 °C"'),
        "must be at least min_temperature",
    )


def test_max_below_min(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(
        errors(min_temperature='"50 °C"', max_temperature='"45 °C"'),
        "must be at least min_temperature",
    )


def test_dead_band_and_over_run_too_small(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(
        errors(dead_band='"0.2 °C"', over_run='"0.2 °C"'),
        "The sum of dead_band",
    )


@pytest.mark.parametrize(
    ("key", "value"),
    [
        ("dead_band", "hot"),
        ("min_temperature", "warm"),
        ("target_temperature_step", "big"),
    ],
)
def test_invalid_values(errors: Callable[..., list[str]], key: str, value: str) -> None:
    assert errors(**{key: value})


def test_unknown_source(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(errors(source_water_heater="nope"), "Couldn't find ID 'nope'")


def test_source_must_be_a_water_heater(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(errors(source_water_heater="tank_temp"), "tank_temp")


def test_sensor_must_be_a_sensor(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(
        errors(temperature_sensor="source_heater", temperature_sensor_offset="0"),
        "source_heater",
    )


def test_unknown_key(errors: Callable[..., list[str]]) -> None:
    _assert_invalid(
        errors(hysteresis="1"),
        "extra keys not allowed @ data['water_heater'][1]['hysteresis']",
    )
