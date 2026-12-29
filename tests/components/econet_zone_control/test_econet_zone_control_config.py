"""Configuration and code generation tests for econet_zone_control.

These run ESPHome's own validation and code generation on small configs, in process, so
they need the esphome package but no toolchain. The decision logic has its own C++ tests
next to this file (zone_core_test.cpp).

econet_zone_control is a client of the econet hub, which is not part of ESPHome. As in
devices/hvac.yaml it is fetched from github://esphome-econet/esphome-econet, so the first
test of a session needs network access; the clone is then shared by every test.

Run with: pytest tests/components/econet_zone_control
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

# What every generated config starts with: a board, the econet hub and its uart.
BASE = f"""
esphome:
  name: econet-zone-control-test
esp32:
  board: esp32dev
  framework:
    type: esp-idf
external_components:
  - source: github://esphome-econet/esphome-econet
    components: [econet]
  - source:
      type: local
      path: {COMPONENTS.as_posix()}
    components: [econet_zone_control]
logger:
uart:
  id: uart_bus
  rx_pin: GPIO16
  tx_pin: GPIO17
  baud_rate: 38400
econet:
  src_address: 0x380
"""

# The smallest climate that validates. Keys that a test changes are last, so they can be
# overridden by appending to this block, or replaced with _without().
MINIMAL = """
climate:
  - platform: econet_zone_control
    id: zones
    name: Zones
    operating_mode_datapoint: HVACMODE
    mode_datapoint: STATMODE
    modes:
      0: heat
      4: "off"
    zones:
      - src_address: 0x380
        request_mod: 10
        is_primary: true
      - src_address: 0x680
        request_mod: 11
    automatic_fan_mode: 0
    fan_modes:
      - fan_mode: 2
        minimum_temperature_delta: 1°F
"""

# The climate of devices/hvac.yaml, every option set
FULL = """
climate:
  - platform: econet_zone_control
    id: home
    name: Home
    request_mod: 10
    request_once: true
    src_address: 0x380
    operating_mode_datapoint: HVACMODE
    mode_datapoint: STATMODE
    modes:
      0: heat
      1: cool
      2: heat_cool
      3: fan_only
      4: "off"
    current_temperature_datapoint: SPT
    target_temperature_low_datapoint: HEATSETP
    target_temperature_high_datapoint: COOLSETP
    fan_mode_datapoint: STAT_FAN
    fan_mode_no_schedule_datapoint: STATNFAN
    current_humidity_datapoint: RELH7005
    zones:
      - src_address: 0x380
        request_mod: 10
      - src_address: 0x680
        request_mod: 11
        is_primary: true
      - src_address: 0x681
        request_mod: none
    automatic_fan_mode: 5
    fan_modes:
      - fan_mode: 2
        minimum_temperature_delta: 0°F
      - fan_mode: 3
        minimum_temperature_delta: 2°F
      - fan_mode: 4
        minimum_temperature_delta: 1.5°C
switch:
  - platform: econet_zone_control
    name: Idle Fan Control
"""


@pytest.fixture(scope="session")
def workdir(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """One directory for every test, so econet is cloned into its .esphome only once."""
    return tmp_path_factory.mktemp("econet_zone_control")


@pytest.fixture(autouse=True)
def reset_core() -> Generator[None]:
    """Leave nothing of one config behind for the next."""
    token = final_validate.full_config.set(Config())
    yield
    final_validate.full_config.reset(token)
    CORE.reset()


def _write(workdir: Path, body: str) -> Path:
    path = workdir / "test.yaml"
    path.write_text(BASE + textwrap.dedent(body), encoding="utf-8")
    return path


def _without(block: str, key: str) -> str:
    """The block with the climate's top-level key and anything nested under it removed."""
    lines = block.splitlines()
    out: list[str] = []
    skipping = False
    for line in lines:
        if line.startswith(f"    {key}:"):
            skipping = True
            continue
        if skipping and (line.startswith("      ") or not line.strip()):
            continue
        skipping = False
        out.append(line)
    return "\n".join(out) + "\n"


@pytest.fixture
def errors(workdir: Path) -> Callable[[str], list[str]]:
    """Validate a config made of BASE and the given YAML, and return its errors."""

    def validator(body: str) -> list[str]:
        CORE.config_path = _write(workdir, body)
        return [str(error) for error in load_config({}).errors]

    return validator


@pytest.fixture
def generate(workdir: Path) -> Callable[[str], str]:
    """Validate a config made of BASE and the given YAML, and return its generated C++."""

    def generator(body: str) -> str:
        CORE.config_path = _write(workdir, body)
        config = load_config({})
        assert not config.errors, [str(error) for error in config.errors]
        CORE.config = config
        generate_cpp_contents(config)
        return CORE.cpp_global_section + CORE.cpp_main_section

    return generator


def _assert_invalid(found: list[str], expected: str) -> None:
    assert found, f"The config is valid, expected an error with '{expected}'"
    assert any(expected in error for error in found), found


def _assert_required(found: list[str], key: str) -> None:
    _assert_invalid(found, "required key not provided")
    assert any(
        "required key not provided" in error and error.endswith(f"['{key}']")
        for error in found
    ), found


def _fan_modes(main: str, var: str) -> list[tuple[float, int]]:
    return [
        (float(delta), int(mode))
        for delta, mode in re.findall(
            rf"{var}->add_fan_mode\(([-0-9.e]+)f?, (\d+)\)", main
        )
    ]


# ── Configs that must validate and generate ──────────────────────────────────


def test_minimal_config(generate: Callable[[str], str]) -> None:
    main = generate(MINIMAL)

    assert "new(zones) econet_zone_control::EcoNetZoneControl()" in main
    assert "App.register_component_(zones" in main
    assert "zones->set_econet_parent(econet_" in main
    # The econet client options default to no request and no source address
    assert "zones->set_request_mod(0)" in main
    assert "zones->set_request_once(false)" in main
    assert "zones->set_src_adr(0)" in main

    assert 'zones->set_operating_mode_id("HVACMODE")' in main
    assert 'zones->set_mode_id("STATMODE")' in main
    assert "zones->init_modes(2)" in main
    assert "zones->add_mode(0, climate::CLIMATE_MODE_HEAT)" in main
    assert "zones->add_mode(4, climate::CLIMATE_MODE_OFF)" in main

    assert "zones->init_zones(2)" in main
    assert "zones->add_zone(10, 896, true)" in main
    # is_primary defaults to false
    assert "zones->add_zone(11, 1664, false)" in main

    # Optional datapoints default to empty, which the C++ treats as not configured
    for setter in (
        "set_current_temperature_id",
        "set_target_temperature_low_id",
        "set_target_temperature_high_id",
        "set_fan_mode_id",
        "set_fan_mode_no_schedule_id",
        "set_current_humidity_id",
    ):
        assert f'zones->{setter}("")' in main, setter

    assert "zones->set_automatic_fan_mode(0)" in main
    assert "zones->init_fan_modes(1)" in main
    fan_modes = _fan_modes(main, "zones")
    assert len(fan_modes) == 1
    # Temperature deltas are converted to Celsius degrees
    assert fan_modes[0][0] == pytest.approx(1 / 1.8)
    assert fan_modes[0][1] == 2

    # Without the switch platform there is no switch
    assert "set_idle_fan_control_switch" not in main


def test_full_config(generate: Callable[[str], str]) -> None:
    main = generate(FULL)

    assert "home->set_request_mod(10)" in main
    assert "home->set_request_once(true)" in main
    assert "home->set_src_adr(896)" in main

    assert "home->init_modes(5)" in main
    for index, mode in enumerate(("HEAT", "COOL", "HEAT_COOL", "FAN_ONLY", "OFF")):
        assert f"home->add_mode({index}, climate::CLIMATE_MODE_{mode})" in main

    assert 'home->set_current_temperature_id("SPT")' in main
    assert 'home->set_target_temperature_low_id("HEATSETP")' in main
    assert 'home->set_target_temperature_high_id("COOLSETP")' in main
    assert 'home->set_fan_mode_id("STAT_FAN")' in main
    assert 'home->set_fan_mode_no_schedule_id("STATNFAN")' in main
    assert 'home->set_current_humidity_id("RELH7005")' in main

    # Zones keep their order; the primary need not be the first; "none" is -1
    assert "home->init_zones(3)" in main
    zones = re.findall(r"home->add_zone\((-?\d+), (\d+), (true|false)\)", main)
    assert zones == [
        ("10", "896", "false"),
        ("11", "1664", "true"),
        ("-1", "1665", "false"),
    ]

    assert "home->set_automatic_fan_mode(5)" in main
    assert "home->init_fan_modes(3)" in main
    fan_modes = _fan_modes(main, "home")
    assert [mode for _, mode in fan_modes] == [2, 3, 4]
    assert fan_modes[0][0] == pytest.approx(0.0)
    assert fan_modes[1][0] == pytest.approx(2 / 1.8)
    assert fan_modes[2][0] == pytest.approx(1.5)


def test_switch(generate: Callable[[str], str]) -> None:
    main = generate(FULL)

    assert "home->set_idle_fan_control_switch(" in main
    # Turning the switch applies straight to the climate
    assert "home->set_idle_fan_control(state)" in main
    # Idle fan control is on unless the switch was turned off before a reboot
    assert "SWITCH_RESTORE_DEFAULT_ON" in main
    assert "icon:mdi:fan" in main


def test_switch_restore_mode_can_be_changed(generate: Callable[[str], str]) -> None:
    main = generate(
        MINIMAL
        + """
switch:
  - platform: econet_zone_control
    name: Idle Fan Control
    restore_mode: ALWAYS_OFF
"""
    )
    assert "SWITCH_ALWAYS_OFF" in main


def test_switch_picks_the_climate_by_id(generate: Callable[[str], str]) -> None:
    second = MINIMAL.replace("climate:\n", "").replace("id: zones", "id: other")
    second = second.replace("name: Zones", "name: Other")
    main = generate(
        MINIMAL
        + second
        + """
switch:
  - platform: econet_zone_control
    name: Idle Fan Control
    econet_zone_control_id: other
"""
    )
    assert "other->set_idle_fan_control_switch(" in main
    assert "zones->set_idle_fan_control_switch(" not in main


def test_modes_accept_any_order_of_keys(generate: Callable[[str], str]) -> None:
    body = MINIMAL.replace(
        '      0: heat\n      4: "off"\n', '      7: "off"\n      2: cool\n'
    )
    main = generate(body)
    assert "zones->add_mode(7, climate::CLIMATE_MODE_OFF)" in main
    assert "zones->add_mode(2, climate::CLIMATE_MODE_COOL)" in main


# ── Configs that must be rejected ────────────────────────────────────────────


@pytest.mark.parametrize(
    "key",
    [
        "operating_mode_datapoint",
        "mode_datapoint",
        "modes",
        "zones",
        "automatic_fan_mode",
        "fan_modes",
    ],
)
def test_required_keys(errors: Callable[[str], list[str]], key: str) -> None:
    _assert_required(errors(_without(MINIMAL, key)), key)


def test_needs_two_zones(errors: Callable[[str], list[str]]) -> None:
    body = _without(MINIMAL, "zones") + textwrap.indent(
        textwrap.dedent(
            """\
            zones:
              - src_address: 0x380
                request_mod: 10
                is_primary: true
            """
        ),
        "    ",
    )
    _assert_invalid(errors(body), "at least 2")


def test_needs_a_primary_zone(errors: Callable[[str], list[str]]) -> None:
    body = MINIMAL.replace("        is_primary: true\n", "")
    _assert_invalid(errors(body), "Exactly one zone must have is_primary: true")


def test_only_one_primary_zone(errors: Callable[[str], list[str]]) -> None:
    body = MINIMAL.replace(
        "        request_mod: 11\n",
        "        request_mod: 11\n        is_primary: true\n",
    )
    _assert_invalid(errors(body), "(found 2)")


def test_zone_needs_address_and_request_mod(
    errors: Callable[[str], list[str]],
) -> None:
    _assert_required(
        errors(MINIMAL.replace("      - src_address: 0x680\n", "      - ")),
        "src_address",
    )
    _assert_required(
        errors(MINIMAL.replace("        request_mod: 11\n", "")),
        "request_mod",
    )


@pytest.mark.parametrize("request_mod", ["16", "-2", "sometimes"])
def test_zone_request_mod_range(
    errors: Callable[[str], list[str]], request_mod: str
) -> None:
    body = MINIMAL.replace("request_mod: 11", f"request_mod: {request_mod}")
    assert errors(body), request_mod


def test_zone_address_is_24_bits(errors: Callable[[str], list[str]]) -> None:
    # Econet addresses are 3 bytes on the wire; a wider one would be truncated
    body = MINIMAL.replace("src_address: 0x680", "src_address: 0x1000000")
    _assert_invalid(errors(body), "at most 16777215")


def test_zone_address_largest(generate: Callable[[str], str]) -> None:
    main = generate(MINIMAL.replace("src_address: 0x680", "src_address: 0xFFFFFF"))
    assert "zones->add_zone(11, 16777215, false)" in main


def test_zone_address_not_negative(errors: Callable[[str], list[str]]) -> None:
    assert errors(MINIMAL.replace("src_address: 0x680", "src_address: -1"))


def test_unknown_mode(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(MINIMAL.replace("0: heat", "0: warm")), "Unknown value")


def test_mode_values_unique(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(
        errors(MINIMAL.replace("0: heat", '0: "off"')),
        "Mode mapping values must be unique",
    )


@pytest.mark.parametrize("key", ["256", "-1", "heat"])
def test_mode_keys_are_uint8(errors: Callable[[str], list[str]], key: str) -> None:
    assert errors(MINIMAL.replace("0: heat", f"{key}: heat")), key


def test_modes_not_templatable(errors: Callable[[str], list[str]]) -> None:
    body = _without(MINIMAL, "modes") + '    modes: !lambda "return {};"\n'
    assert errors(body)


@pytest.mark.parametrize("value", ["256", "-1", "auto"])
def test_automatic_fan_mode_is_uint8(
    errors: Callable[[str], list[str]], value: str
) -> None:
    assert errors(
        MINIMAL.replace("automatic_fan_mode: 0", f"automatic_fan_mode: {value}")
    ), value


def test_fan_modes_not_empty(errors: Callable[[str], list[str]]) -> None:
    body = _without(MINIMAL, "fan_modes") + "    fan_modes: []\n"
    _assert_invalid(errors(body), "at least 1")


@pytest.mark.parametrize("value", ["256", "-1"])
def test_fan_mode_is_uint8(errors: Callable[[str], list[str]], value: str) -> None:
    assert errors(MINIMAL.replace("fan_mode: 2", f"fan_mode: {value}")), value


def test_fan_mode_entry_needs_both_keys(errors: Callable[[str], list[str]]) -> None:
    _assert_required(
        errors(MINIMAL.replace("        minimum_temperature_delta: 1°F\n", "")),
        "minimum_temperature_delta",
    )
    _assert_required(
        errors(
            MINIMAL.replace("      - fan_mode: 2\n        minimum", "      - minimum")
        ),
        "fan_mode",
    )


def test_fan_mode_delta_not_negative(errors: Callable[[str], list[str]]) -> None:
    body = MINIMAL.replace(
        "minimum_temperature_delta: 1°F", "minimum_temperature_delta: -1°F"
    )
    assert errors(body)


def test_fan_mode_delta_needs_unit(errors: Callable[[str], list[str]]) -> None:
    body = MINIMAL.replace(
        "minimum_temperature_delta: 1°F", "minimum_temperature_delta: warm"
    )
    assert errors(body)


def test_request_mod_of_hub_client(errors: Callable[[str], list[str]]) -> None:
    body = MINIMAL + "    request_mod: 16\n"
    assert errors(body)


def test_switch_needs_the_climate(errors: Callable[[str], list[str]]) -> None:
    body = """
switch:
  - platform: econet_zone_control
    name: Idle Fan Control
"""
    assert errors(body)


def test_needs_econet_hub(workdir: Path) -> None:
    path = workdir / "test.yaml"
    path.write_text(
        BASE.replace("econet:\n  src_address: 0x380\n", "") + textwrap.dedent(MINIMAL),
        encoding="utf-8",
    )
    CORE.config_path = path
    found = [str(error) for error in load_config({}).errors]
    _assert_invalid(found, "econet")
