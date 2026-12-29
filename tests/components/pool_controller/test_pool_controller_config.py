"""Configuration and code generation tests for pool_controller.

These run ESPHome's own validation and code generation on small configs, in process, so
they need the esphome package but no toolchain. The hardware-independent decisions in
pump_core.cpp have their own C++ tests next to this file.

Run with: pytest tests/components/pool_controller

Named apart from the other components' test_config.py files: tests/ has no __init__.py, so
pytest needs every test module basename to be unique.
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
  name: pool-controller-test
host:
external_components:
  - source:
      type: local
      path: {COMPONENTS.as_posix()}
    components: [pool_controller]
logger:
time:
  - platform: host
    id: clock_source
output:
  - platform: template
    id: pump_relay
    type: binary
    write_action:
      - logger.log: pump
  - platform: template
    id: aux_relay
    type: binary
    write_action:
      - logger.log: aux
  - platform: template
    id: heater_relay
    type: binary
    write_action:
      - logger.log: heater
binary_sensor:
  - platform: template
    id: flow
sensor:
  - platform: template
    id: current
  - platform: template
    id: temperature
"""

# A primary pump with nothing optional. Anything indented by four spaces after it
# lands in the pump.
PRIMARY = """
pool_controller:
  primary_pump:
    id: pool_pump
    name: "Pump"
    output: pump_relay
    schedule_select:
      id: pump_schedule
      name: "Pump Schedule"
"""


def _schedule(*runtimes: str, name: str = "Normal") -> str:
    """A primary pump with one schedule made of the given runtime lines."""
    body = "\n".join(
        textwrap.indent(textwrap.dedent(runtime).strip(), "          ")
        for runtime in runtimes
    )
    return (
        PRIMARY + f"    schedules:\n      - name: {name}\n        runtimes:\n{body}\n"
    )


def _runtime(
    start: str = '"6:00"', end: str = '"8:00"', minutes: int = 30, days: str = ""
) -> str:
    lines = f"- start_time: {start}\n  end_time: {end}\n  minutes_per_hour: {minutes}"
    if days:
        lines += f"\n  days_of_week: {days}"
    return lines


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
    CORE.config_path = path
    return [str(error) for error in load_config({}).errors]


@pytest.fixture
def errors(tmp_path: Path) -> Callable[[str], list[str]]:
    """Validate a config made of BASE and the given YAML, and return its errors."""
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
    """Like generate, for a config made of BASE and the given YAML."""
    return lambda body: generate(_write(tmp_path, body))


def _assert_invalid(found: list[str], expected: str) -> None:
    assert found, f"The config is valid, expected an error with '{expected}'"
    assert any(expected in error for error in found), found


def _entity_name(main: str, name: str) -> bool:
    return f'ESPHOME_PSTR("{name}")' in main


# ── Configs that must validate and generate ──────────────────────────────────


def test_minimal_config(generate: Callable[[Path], str]) -> None:
    main = generate(HERE / "config" / "minimal.yaml")

    # Hub defaults
    assert "pool_controller_poolcontroller_id->set_rtc(clock_source)" in main
    assert "pool_controller_poolcontroller_id->set_sequence_delay(2000)" in main
    assert "pool_controller_poolcontroller_id->set_state_save_interval(300000)" in main
    assert "pool_controller_poolcontroller_id->set_max_resume_age(600)" in main
    assert "set_primary_pump(pool_pump)" in main
    for setter in (
        "set_disable_pumps_sensor",
        "set_auxiliary_pumps",
        "set_pool_heater",
    ):
        assert setter not in main, setter

    # The pump
    assert "pool_pump->set_output(pump_relay)" in main
    assert "pool_pump->set_rtc(clock_source)" in main
    assert "pool_pump->set_sequence_delay(2000)" in main
    assert "add_schedule" not in main
    # Without sensors none of their settings or entities are generated
    for setter in (
        "set_current_sensor",
        "set_current_on_threshold",
        "set_flow_sensor",
        "set_anomaly_status_binary_sensor",
        "set_no_current_binary_sensor",
        "set_unexpected_flow_binary_sensor",
        "set_flow_loss_binary_sensor",
        "add_on_anomaly_callback",
    ):
        assert setter not in main, setter
    assert not _entity_name(main, "Pump Anomaly Detection")

    # The schedule select has only the built-in options
    assert '{"Off", "Always"}' in main
    assert "set_pump_switch(pool_pump)" in main


def test_full_config(generate: Callable[[Path], str]) -> None:
    main = generate(HERE / "config" / "full.yaml")

    # Hub
    hub = "pool_controller_poolcontroller_id"
    assert f"{hub}->set_sequence_delay(5000)" in main
    assert f"{hub}->set_state_save_interval(120000)" in main
    assert f"{hub}->set_max_resume_age(1800)" in main
    assert f"{hub}->set_disable_pumps_sensor(pumps_disabled)" in main
    assert f"{hub}->set_auxiliary_pumps({{cleaner}})" in main
    assert f"{hub}->set_pool_heater(pool_heater)" in main

    # Every pump gets the hub's delay and disable sensor
    for pump in ("pool_pump", "cleaner"):
        assert f"{pump}->set_sequence_delay(5000)" in main
        assert f"{pump}->set_disable_pumps_sensor(pumps_disabled)" in main
        assert f"{pump}->set_rtc(clock_source)" in main

    # Schedules: minutes since midnight, minutes per hour and a Sunday-first day mask
    assert 'pool_pump->add_schedule("Normal")' in main
    assert "pool_pump->add_runtime_to_last_schedule(240, 360, 60, 127)" in main
    # Monday to Friday is bits 1 to 5, the weekend bits 0 and 6
    assert "pool_pump->add_runtime_to_last_schedule(360, 1080, 40, 62)" in main
    assert "pool_pump->add_runtime_to_last_schedule(360, 1320, 20, 65)" in main
    assert 'pool_pump->add_schedule("Night")' in main
    # 24:00 is the end of the day
    assert "pool_pump->add_runtime_to_last_schedule(1260, 1440, 30, 127)" in main
    # Schedules are emitted in order, each runtime after its own schedule
    assert main.index('add_schedule("Normal")') < main.index("(240, 360, 60, 127)")
    assert main.index("(360, 1320, 20, 65)") < main.index('add_schedule("Night")')
    assert main.index('add_schedule("Night")') < main.index("(1260, 1440, 30, 127)")
    assert 'cleaner->add_schedule("Daily")' in main
    assert "cleaner->add_runtime_to_last_schedule(240, 300, 60, 127)" in main

    # Select options: Off, the user's schedules, then the built-in last one
    assert '{"Off", "Normal", "Night", "Always"}' in main
    assert '{"Off", "Daily", "When Pump is Running"}' in main
    assert "pump_schedule->set_pump_switch(pool_pump)" in main
    assert "cleaner_schedule->set_pump_switch(cleaner)" in main

    # Current sensing, with the settings given
    assert "pool_pump->set_current_sensor(pump_current)" in main
    assert "pool_pump->set_current_on_threshold(1.5f)" in main
    assert "pool_pump->set_current_timeout_ms(45000)" in main
    assert "pool_pump->set_anomaly_threshold_pct(15)" in main
    assert "pool_pump->set_learning_samples(500)" in main
    # and the defaults
    assert "cleaner->set_current_on_threshold(0.5f)" in main
    assert "cleaner->set_current_timeout_ms(30000)" in main
    assert "cleaner->set_anomaly_threshold_pct(10)" in main
    assert "cleaner->set_learning_samples(200)" in main

    # Flow sensing
    assert "pool_pump->set_flow_sensor(pump_flow)" in main
    assert "pool_pump->set_flow_timeout_ms(4000)" in main
    assert "cleaner->set_flow_timeout_ms(2000)" in main

    # Entities named after their pump, unless named in the config
    for name in (
        "Pump Anomaly Detection",
        "Pump Reset Anomaly Baseline",
        "Pump Anomaly Status",
        "Pump No Current",
        "Pump Current Sensor Stale",
        "Pump Unexpected Flow",
        "Pump Flow Loss",
        "Cleaner Anomaly Detection",
        "Cleaner Anomaly Reason",
        "Cleaner Flow Loss",
        "Why",
    ):
        assert _entity_name(main, name), name
    assert not _entity_name(main, "Pump Anomaly Reason")
    for pump in ("pool_pump", "cleaner"):
        for setter in (
            "set_anomaly_status_binary_sensor(",
            "set_anomaly_reason_text_sensor(",
            "set_no_current_binary_sensor(",
            "set_current_stale_binary_sensor(",
            "set_unexpected_flow_binary_sensor(",
            "set_flow_loss_binary_sensor(",
        ):
            assert f"{pump}->{setter}" in main, f"{pump}->{setter}"
    assert "->set_pump(pool_pump)" in main
    assert "->set_pump(cleaner)" in main
    assert "pool_pump->reset_anomaly_baseline()" in main
    assert "cleaner->reset_anomaly_baseline()" in main
    assert "SWITCH_RESTORE_DEFAULT_ON" in main

    # on_anomaly only on the pump that has one
    assert "pool_pump->add_on_anomaly_callback(" in main
    assert "cleaner->add_on_anomaly_callback(" not in main

    # Auxiliary pump wiring
    assert "cleaner->set_primary_pump(pool_pump)" in main

    # Heater: 1 °F of deadband is 5/9 °C, 0.5 °C overrun stays as it is
    deadband = re.search(r"pool_heater->set_deadband\(([0-9.]+)f\)", main)
    assert deadband is not None
    assert float(deadband[1]) == pytest.approx(5 / 9)
    assert "pool_heater->set_overrun(0.5f)" in main
    assert "pool_heater->set_temperature_sensor(water_temperature)" in main
    assert "pool_heater->set_heater_output(heater_relay)" in main
    assert "pool_heater->set_primary_pump(pool_pump)" in main
    assert "pool_pump->set_pool_heater(pool_heater)" in main


def test_heater_defaults_to_half_a_degree_fahrenheit(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        PRIMARY
        + """
  pool_heater:
    id: pool_heater
    name: "Heater"
    output: heater_relay
    temperature_sensor: temperature
"""
    )
    for setter in ("set_deadband", "set_overrun"):
        value = re.search(rf"pool_heater->{setter}\(([0-9.]+)f\)", main)
        assert value is not None, setter
        assert float(value[1]) == pytest.approx(0.5 * 5 / 9)


def test_flow_loss_needs_a_current_sensor(generate_body: Callable[[str], str]) -> None:
    main = generate_body(PRIMARY + "    flow_sensor: flow\n")
    assert "pool_pump->set_flow_sensor(flow)" in main
    assert "pool_pump->set_unexpected_flow_binary_sensor(" in main
    # Without current there is nothing to prove the motor is running, so no flow loss
    assert "set_flow_loss_binary_sensor" not in main
    assert "set_current_sensor" not in main
    assert not _entity_name(main, "Pump Flow Loss")


def test_current_without_flow(generate_body: Callable[[str], str]) -> None:
    main = generate_body(PRIMARY + "    current_sensor: current\n")
    assert "pool_pump->set_current_sensor(current)" in main
    assert "pool_pump->set_no_current_binary_sensor(" in main
    for setter in ("set_flow_sensor", "set_unexpected_flow_binary_sensor"):
        assert setter not in main, setter


def test_entity_names_can_be_set(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        PRIMARY
        + """
    current_sensor: current
    flow_sensor: flow
    anomaly_detection_switch:
      name: "Detect"
    anomaly_baseline_reset_button:
      name: "Relearn"
    anomaly_status_binary_sensor:
      name: "Odd"
    no_current_binary_sensor:
      name: "Dead"
    current_stale_binary_sensor:
      name: "Frozen"
    flow_loss_binary_sensor:
      name: "Dry"
    unexpected_flow_binary_sensor:
      name: "Leak"
"""
    )
    for name in ("Detect", "Relearn", "Odd", "Dead", "Frozen", "Dry", "Leak"):
        assert _entity_name(main, name), name
    for name in ("Anomaly Detection", "No Current", "Flow Loss", "Unexpected Flow"):
        assert not _entity_name(main, f"Pump {name}"), name


def test_auxiliary_option_uses_the_primary_pump_name(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        PRIMARY.replace('name: "Pump"', 'name: "Main Pump"')
        + """
  auxiliary_pumps:
    - id: aux
      name: "Aux"
      output: aux_relay
      schedule_select:
        name: "Aux Schedule"
"""
    )
    assert '{"Off", "When Main Pump is Running"}' in main
    assert "aux->set_primary_pump(pool_pump)" in main


def test_several_auxiliary_pumps(generate_body: Callable[[str], str]) -> None:
    aux = """
    - id: {id}
      name: "{id}"
      output: aux_relay
      schedule_select:
        name: "{id} Schedule"
"""
    main = generate_body(
        PRIMARY
        + "  auxiliary_pumps:"
        + aux.format(id="aux_one")
        + aux.format(id="aux_two")
    )
    assert "set_auxiliary_pumps({aux_one, aux_two})" in main


def test_runtimes_on_different_days_may_overlap(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        _schedule(
            _runtime('"6:00"', '"18:00"', 40, "MON-FRI"),
            _runtime('"6:00"', '"22:00"', 20, "SAT,SUN"),
        )
    )
    assert "add_runtime_to_last_schedule(360, 1080, 40, 62)" in main
    assert "add_runtime_to_last_schedule(360, 1320, 20, 65)" in main


def test_adjacent_runtimes_do_not_overlap(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        _schedule(_runtime('"4:00"', '"6:00"', 60), _runtime('"6:00"', '"8:00"', 10))
    )
    assert "add_runtime_to_last_schedule(240, 360, 60, 127)" in main
    assert "add_runtime_to_last_schedule(360, 480, 10, 127)" in main


def test_runtime_bounds(generate_body: Callable[[str], str]) -> None:
    main = generate_body(_schedule(_runtime('"0:00"', '"24:00"', 1)))
    assert "add_runtime_to_last_schedule(0, 1440, 1, 127)" in main


def test_single_day(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        _schedule(
            _runtime(days="SUN"),
            _runtime('"9:00"', '"10:00"', 15, "SAT"),
        )
    )
    assert "add_runtime_to_last_schedule(360, 480, 30, 1)" in main
    assert "add_runtime_to_last_schedule(540, 600, 15, 64)" in main


def test_same_schedule_name_on_different_pumps(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        _schedule(_runtime())
        + """
  auxiliary_pumps:
    - id: aux
      name: "Aux"
      output: aux_relay
      schedule_select:
        name: "Aux Schedule"
      schedules:
        - name: Normal
          runtimes:
            - start_time: "6:00"
              end_time: "7:00"
              minutes_per_hour: 10
"""
    )
    assert 'pool_pump->add_schedule("Normal")' in main
    assert 'aux->add_schedule("Normal")' in main


def test_on_anomaly_passes_the_reason(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        PRIMARY
        + """
    current_sensor: current
    on_anomaly:
      - logger.log:
          format: "anomaly %s"
          args: ["x.c_str()"]
"""
    )
    assert "pool_pump->add_on_anomaly_callback(" in main
    assert "StringRef x" in main


# ── Configs that must be rejected ────────────────────────────────────────────


def test_primary_pump_is_required(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors("pool_controller:\n  sequence_delay: 2s\n"), "primary_pump")


def test_pump_output_is_required(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(PRIMARY.replace("    output: pump_relay\n", "")), "output")


def test_schedule_select_is_required(errors: Callable[[str], list[str]]) -> None:
    body = PRIMARY.split("    schedule_select:", maxsplit=1)[0]
    _assert_invalid(errors(body), "schedule_select")


def test_auxiliary_pump_needs_a_schedule_select(
    errors: Callable[[str], list[str]],
) -> None:
    body = PRIMARY + "  auxiliary_pumps:\n    - id: aux\n      output: aux_relay\n"
    _assert_invalid(errors(body), "schedule_select")


def test_output_must_be_binary(errors: Callable[[str], list[str]]) -> None:
    body = PRIMARY.replace("output: pump_relay", "output: current")
    _assert_invalid(errors(body), "inherit from output::BinaryOutput")


def test_unknown_key(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(PRIMARY + "    speed: 3\n"), "speed")


def test_requires_a_clock(tmp_path: Path) -> None:
    path = tmp_path / "test.yaml"
    path.write_text(
        BASE.replace("time:\n  - platform: host\n    id: clock_source\n", "")
        + textwrap.dedent(PRIMARY),
        encoding="utf-8",
    )
    _assert_invalid(_errors(path), "requires component time")


@pytest.mark.parametrize("minutes", [0, 61, -5])
def test_minutes_per_hour_range(
    errors: Callable[[str], list[str]], minutes: int
) -> None:
    _assert_invalid(errors(_schedule(_runtime(minutes=minutes))), "minutes_per_hour")


def test_start_time_must_be_on_the_hour(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(_schedule(_runtime(start='"6:30"'))), "on the hour")


def test_end_time_must_be_on_the_hour(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(_schedule(_runtime(end='"7:15"'))), "on the hour")


def test_start_time_cannot_be_midnight_at_the_end(
    errors: Callable[[str], list[str]],
) -> None:
    _assert_invalid(errors(_schedule(_runtime(start='"24:00"'))), "start_time")


@pytest.mark.parametrize("end", ['"24:30"', '"25:00"', '"nonsense"'])
def test_invalid_end_time(errors: Callable[[str], list[str]], end: str) -> None:
    _assert_invalid(errors(_schedule(_runtime(end=end))), "end_time")


def test_unquoted_times_are_rejected(errors: Callable[[str], list[str]]) -> None:
    # YAML 1.1 reads 21:00 as the base-60 integer 1260, so times must be quoted
    _assert_invalid(errors(_schedule(_runtime("21:00", "24:00"))), "Invalid time")


@pytest.mark.parametrize(("start", "end"), [('"8:00"', '"6:00"'), ('"6:00"', '"6:00"')])
def test_start_must_be_before_end(
    errors: Callable[[str], list[str]], start: str, end: str
) -> None:
    _assert_invalid(errors(_schedule(_runtime(start, end))), "must be before")


def test_overlapping_runtimes(errors: Callable[[str], list[str]]) -> None:
    body = _schedule(_runtime('"4:00"', '"8:00"', 60), _runtime('"7:00"', '"9:00"', 10))
    _assert_invalid(errors(body), "overlaps")


def test_overlapping_runtimes_on_a_shared_day(
    errors: Callable[[str], list[str]],
) -> None:
    body = _schedule(
        _runtime('"6:00"', '"18:00"', 40, "MON-FRI"),
        _runtime('"6:00"', '"22:00"', 20, "FRI-SUN"),
    )
    _assert_invalid(errors(body), "overlaps")


def test_runtime_with_no_days_overlaps_every_day(
    errors: Callable[[str], list[str]],
) -> None:
    body = _schedule(_runtime(days="SAT"), _runtime('"7:00"', '"9:00"', 10))
    _assert_invalid(errors(body), "overlaps")


def test_invalid_day(errors: Callable[[str], list[str]]) -> None:
    _assert_invalid(errors(_schedule(_runtime(days="FUNDAY"))), "days_of_week")


def test_schedule_needs_a_runtime(errors: Callable[[str], list[str]]) -> None:
    body = PRIMARY + "    schedules:\n      - name: Empty\n        runtimes: []\n"
    _assert_invalid(errors(body), "at least one runtime")


def test_schedule_needs_a_name(errors: Callable[[str], list[str]]) -> None:
    body = _schedule(_runtime()).replace("- name: Normal\n", "- runtimes_label: x\n")
    _assert_invalid(errors(body), "required key not provided")


def test_duplicate_schedule_names(errors: Callable[[str], list[str]]) -> None:
    body = (
        _schedule(_runtime())
        + "      - name: Normal\n        runtimes:\n"
        + textwrap.indent(_runtime('"9:00"', '"10:00"'), "          ")
        + "\n"
    )
    _assert_invalid(errors(body), "Duplicate schedule name 'Normal'")


def test_on_anomaly_needs_a_current_sensor(errors: Callable[[str], list[str]]) -> None:
    body = PRIMARY + "    on_anomaly:\n      - logger.log: odd\n"
    _assert_invalid(errors(body), "current_sensor is required")


@pytest.mark.parametrize(
    ("option", "value"),
    [
        ("anomaly_threshold_pct", 0),
        ("anomaly_threshold_pct", 101),
        ("learning_samples", 9),
        ("learning_samples", 10001),
        ("current_on_threshold", -0.1),
        ("current_timeout", "500ms"),
        ("flow_timeout", "-1s"),
    ],
)
def test_pump_option_out_of_range(
    errors: Callable[[str], list[str]], option: str, value: object
) -> None:
    body = PRIMARY + f"    current_sensor: current\n    {option}: {value}\n"
    _assert_invalid(errors(body), option)


@pytest.mark.parametrize(
    ("option", "value"),
    [
        ("anomaly_threshold_pct", 1),
        ("anomaly_threshold_pct", 100),
        ("learning_samples", 10),
        ("learning_samples", 10000),
        ("current_timeout", "1s"),
    ],
)
def test_pump_option_at_its_limit(
    generate_body: Callable[[str], str], option: str, value: object
) -> None:
    generate_body(PRIMARY + f"    current_sensor: current\n    {option}: {value}\n")


@pytest.mark.parametrize(
    ("option", "value"),
    [("max_resume_age", "0s"), ("max_resume_age", "500ms"), ("sequence_delay", "-1s")],
)
def test_hub_option_out_of_range(
    errors: Callable[[str], list[str]], option: str, value: str
) -> None:
    body = PRIMARY.replace(
        "pool_controller:\n", f"pool_controller:\n  {option}: {value}\n"
    )
    _assert_invalid(errors(body), option)


def test_disable_pumps_sensor_must_be_a_binary_sensor(
    errors: Callable[[str], list[str]],
) -> None:
    body = PRIMARY.replace(
        "pool_controller:\n", "pool_controller:\n  disable_pumps_sensor: current\n"
    )
    _assert_invalid(errors(body), "inherit from binary_sensor::BinarySensor")


@pytest.mark.parametrize("missing", ["output", "temperature_sensor"])
def test_heater_requires(errors: Callable[[str], list[str]], missing: str) -> None:
    heater = {
        "output": "    output: heater_relay\n",
        "temperature_sensor": "    temperature_sensor: temperature\n",
    }
    body = PRIMARY + '  pool_heater:\n    id: pool_heater\n    name: "Heater"\n'
    body += "".join(line for key, line in heater.items() if key != missing)
    _assert_invalid(errors(body), missing)


# ── Known problems ───────────────────────────────────────────────────────────


@pytest.mark.xfail(
    strict=True,
    reason="README and the C++ default say max_resume_age defaults to 15min, "
    "but the schema default (always emitted) is 10min",
)
def test_max_resume_age_default_matches_readme(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(PRIMARY)
    assert "set_max_resume_age(900)" in main
