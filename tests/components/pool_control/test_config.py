"""Configuration and code generation tests for pool_control.

These run ESPHome's own validation and code generation on small configs, in process, so
they need the esphome package but no toolchain. The control logic has its own C++ tests
next to this file.

Run with: pytest tests/components/pool_control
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
  name: pool-control-test
host:
external_components:
  - source:
      type: local
      path: {COMPONENTS.as_posix()}
    components: [pool_control]
logger:
time:
  - platform: host
    id: clock_source
output:
  - platform: template
    id: relay_a
    type: binary
    write_action:
      - logger.log: a
  - platform: template
    id: relay_b
    type: binary
    write_action:
      - logger.log: b
  - platform: template
    id: relay_c
    type: binary
    write_action:
      - logger.log: c
  - platform: template
    id: relay_d
    type: binary
    write_action:
      - logger.log: d
"""

SENSORS = """
binary_sensor:
  - platform: template
    id: flow_a
  - platform: template
    id: contactor_a
sensor:
  - platform: template
    id: current_a
  - platform: template
    id: temperature
  - platform: template
    id: return_temperature
"""

PUMP_A = """
pool_control:
  pumps:
    - id: pump_a
      output: relay_a
"""

# Goes straight after PUMP_A, or after any pool_control block that ends with its pumps
HEATER = """
  heaters:
    - id: heater
      output: relay_d
      requires: pump_a
      temperature_sensor: temperature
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


def _defines() -> dict[str, str]:
    """The generated defines and their values as written in C++."""
    return {define.name: str(define.value) for define in CORE.defines}


def _assert_invalid(found: list[str], expected: str) -> None:
    assert found, f"The config is valid, expected an error with '{expected}'"
    assert any(expected in error for error in found), found


# ── Configs that must validate and generate ──────────────────────────────────


def test_minimal_config(generate: Callable[[Path], str]) -> None:
    main = generate(HERE / "config" / "minimal.yaml")

    defines = _defines()
    assert defines["POOL_CONTROL_PUMP_COUNT"] == "1"
    assert defines["POOL_CONTROL_MAX_WINDOWS"] == "1"
    # Without a heater none of the heater code is compiled
    assert "USE_POOL_CONTROL_HEATER" not in defines
    assert "register_pump(pump)" in main
    assert "register_heater" not in main
    assert "pump->set_output(pump_relay)" in main
    assert "pump->set_schedule_count(0)" in main
    assert 'pump->set_name("pump")' in main
    # Nothing optional is wired up
    for setter in ("set_upstream", "set_flow_sensor", "set_current_sensor", "set_time"):
        assert setter not in main


def test_full_config(generate: Callable[[Path], str]) -> None:
    main = generate(HERE / "config" / "full.yaml")

    defines = _defines()
    assert defines["POOL_CONTROL_PUMP_COUNT"] == "2"
    assert defines["POOL_CONTROL_HEATER_COUNT"] == "1"
    # The main pump has three windows over its two schedules, the cleaner one
    assert defines["POOL_CONTROL_MAX_WINDOWS"] == "3"
    assert "USE_POOL_CONTROL_HEATER" in defines

    # Hub
    assert "set_boot_delay(45000)" in main
    assert "set_time(clock_source)" in main
    assert "set_interlocks({emergency_stop})" in main

    # Cleaner pump
    assert "cleaner_pump->set_upstream(main_pump)" in main
    assert "cleaner_pump->set_lead_time(10000)" in main
    assert "cleaner_pump->set_run_on_time(15000)" in main
    assert "cleaner_pump->set_flow_sensor(cleaner_flow)" in main
    assert "NotRunningAction::FAULT" in main
    assert "cleaner_pump->set_min_on_time(60000)" in main
    assert "cleaner_pump->set_min_off_time(120000)" in main
    assert "cleaner_pump->set_schedule_offset(15)" in main
    assert "cleaner_pump->set_interlocks({cover_closed})" in main
    assert "cleaner_pump->add_window(0, 540, 660, 60, 127)" in main
    assert "cleaner_pump->set_feedback_sensor(cleaner_contactor)" in main
    assert "cleaner_pump->set_feedback_timeout(8000)" in main
    assert "cleaner_pump->add_on_state_callback(" in main

    # Main pump
    assert "main_pump->set_current_sensor(main_current)" in main
    assert "main_pump->set_current_on_threshold(1.5f)" in main
    assert "main_pump->set_sensor_timeout(20000)" in main
    assert "NotRunningAction::WARN" in main
    assert "main_pump->set_prime_timeout(40000)" in main
    assert "main_pump->set_loss_timeout(8000)" in main
    assert "main_pump->set_retry_delay(600000)" in main
    assert "main_pump->set_max_retries(3)" in main
    assert "main_pump->set_unexpected_flow_timeout(60000)" in main
    assert "main_pump->set_unexpected_current_timeout(10000)" in main
    assert "main_pump->set_min_off_time(60000)" in main
    assert "main_pump->set_schedule_count(2)" in main
    # Monday to Friday is bits 1 to 5, the weekend bits 0 and 6
    assert "main_pump->add_window(0, 480, 1200, 30, 62)" in main
    assert "main_pump->add_window(0, 390, 1440, 60, 65)" in main
    assert "main_pump->add_window(1, 720, 780, 15, 127)" in main
    assert "main_pump->set_feedback_sensor(main_contactor)" in main
    assert "main_pump->set_feedback_timeout(5000)" in main
    assert "main_pump->add_on_state_callback(" not in main

    # Heater
    assert "pool_heater->set_upstream(main_pump)" in main
    assert "pool_heater->set_temperature_sensor(water_temperature)" in main
    assert "pool_heater->set_temperature_timeout(90000)" in main
    assert "pool_heater->set_settle_time(120000)" in main
    assert "pool_heater->set_cooldown_time(300000)" in main
    assert "pool_heater->set_start_pump(true)" in main
    assert "pool_heater->set_min_on_time(240000)" in main
    assert "pool_heater->set_min_off_time(300000)" in main
    assert "pool_heater->set_heat_overrun(0.5f)" in main
    deadband = re.search(r"pool_heater->set_heat_deadband\(([0-9.]+)f\)", main)
    assert deadband is not None
    assert float(deadband[1]) == pytest.approx(1 / 1.8)
    assert "pool_heater->set_interlocks({cover_closed})" in main
    assert "pool_heater->set_return_temperature_sensor(return_temperature)" in main
    max_return = re.search(
        r"pool_heater->set_max_return_temperature\(([0-9.]+)f\)", main
    )
    assert max_return is not None
    assert float(max_return[1]) == pytest.approx((100 - 32) / 1.8)
    assert "pool_heater->set_ignition_timeout(240000)" in main
    rise = re.search(r"pool_heater->set_min_temperature_rise\(([0-9.]+)f\)", main)
    assert rise is not None
    assert float(rise[1]) == pytest.approx(3 / 1.8)
    assert "pool_heater->set_not_heating_fault(true)" in main
    assert "pool_heater->set_return_sensor_lost_fault(true)" in main
    assert "pool_heater->set_max_heating_time(43200000)" in main
    assert "pool_heater->set_feedback_sensor(heater_contactor)" in main
    assert "pool_heater->set_feedback_timeout(3000)" in main
    assert "pool_heater->add_on_state_callback(" in main

    # Entities
    for setter in (
        "main_pump->set_running_binary_sensor(",
        "main_pump->set_problem_binary_sensor(",
        "cleaner_pump->set_running_binary_sensor(",
        "pool_heater->set_problem_binary_sensor(",
        "main_pump->set_runtime_today_sensor(",
        "main_pump->set_status_text_sensor(",
        "pool_heater->set_status_text_sensor(",
        "main_pump->set_pump_switch(",
        "cleaner_pump->set_pump_switch(",
        "set_service_mode_switch(",
        "main_pump->set_mode_select(",
        "main_pump->set_schedule_select(",
        "cleaner_pump->set_mode_select(",
    ):
        assert setter in main, setter
    assert "main_pump->command_manual(state)" in main
    assert "command_service_mode(state)" in main
    assert "main_pump->command_mode_index(index)" in main
    assert "main_pump->command_schedule(index)" in main
    assert "main_pump->command_reset_fault()" in main
    assert "cleaner_pump->command_reset_fault()" in main
    # Twice: the heater's reset button and the reset action in on_boot
    assert main.count("pool_heater->command_reset_fault()") == 2
    assert "command_stop_all()" in main
    assert '"Off", "Auto", "On"' in main
    assert '"Summer", "Winter"' in main

    # Circulating sensors
    assert "pool_temperature->set_pump(main_pump)" in main
    assert "pool_temperature->set_source(water_temperature)" in main
    assert "pool_temperature->set_settle_time(60000)" in main
    assert "pool_ph->set_source(ph_raw)" in main
    assert "pool_ph->set_settle_time(300000)" in main

    # Estimated free chlorine
    assert "free_chlorine->set_orp_sensor(pool_orp)" in main
    assert "free_chlorine->set_ph_sensor(pool_ph)" in main
    assert "free_chlorine->set_temperature_sensor(pool_temperature)" in main
    assert "free_chlorine->set_cyanuric_acid(40.0f)" in main
    assert "free_chlorine->set_reference_orp(690.0f)" in main
    assert "free_chlorine->set_slope(75.0f)" in main

    # Climate
    assert "set_parent(pool_heater)" in main
    target = re.search(r"set_default_target_temperature\(([0-9.]+)f\)", main)
    assert target is not None
    assert float(target[1]) == pytest.approx((82 - 32) / 1.8)

    # Actions and triggers
    assert "main_pump->command_mode(pool_control::PumpMode::AUTO)" in main
    assert "return esphome::pool_control::PumpMode::ON;" in main
    assert "cleaner_pump->command_run_for(7200000)" in main
    assert "main_pump->running()" in main
    assert "cleaner_pump->has_fault()" in main
    assert "pool_heater->has_fault()" in main
    assert "add_on_fault_callback(" in main
    assert "add_on_warning_callback(" in main


def test_pumps_are_registered_upstream_first(generate: Callable[[Path], str]) -> None:
    """The core decides the pumps in registration order: a pump after the one it requires."""
    main = generate(HERE / "config" / "full.yaml")

    assert main.index("register_pump(main_pump)") < main.index(
        "register_pump(cleaner_pump)"
    )
    # and each pump exists before something points at it
    assert main.index("new(main_pump)") < main.index(
        "cleaner_pump->set_upstream(main_pump)"
    )


def test_chain_declared_backwards_is_sorted(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        """
        pool_control:
          pumps:
            - id: pump_c
              output: relay_c
              requires: pump_b
            - id: pump_b
              output: relay_b
              requires: pump_a
            - id: pump_a
              output: relay_a
            - id: pump_d
              output: relay_d
              requires: pump_a
        """
    )

    order = [main.index(f"register_pump(pump_{name})") for name in "abcd"]
    assert order[0] < order[1] < order[2]
    assert order[0] < order[3]
    assert _defines()["POOL_CONTROL_PUMP_COUNT"] == "4"


def test_requires_short_form_uses_default_times(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        """
        pool_control:
          pumps:
            - id: pump_a
              output: relay_a
            - id: pump_b
              output: relay_b
              requires: pump_a
        """
    )

    assert "pump_b->set_upstream(pump_a)" in main
    assert "pump_b->set_lead_time(5000)" in main
    assert "pump_b->set_run_on_time(5000)" in main


def test_pump_defaults(generate_body: Callable[[str], str]) -> None:
    """The defaults the design document promises."""
    main = generate_body(
        """
        pool_control:
          pumps:
            - id: pump_a
              output: relay_a
        """
    )

    for call in (
        "set_boot_delay(30000)",
        "pump_a->set_sensor_timeout(30000)",
        "NotRunningAction::WARN",
        "pump_a->set_prime_timeout(30000)",
        "pump_a->set_loss_timeout(5000)",
        "pump_a->set_retry_delay(300000)",
        "pump_a->set_max_retries(2)",
        "pump_a->set_unexpected_flow_timeout(30000)",
        "pump_a->set_unexpected_current_timeout(30000)",
        "pump_a->set_min_on_time(0)",
        "pump_a->set_min_off_time(60000)",
        "pump_a->set_schedule_offset(0)",
    ):
        assert call in main, call


def test_heater_defaults(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        PUMP_A
        + HEATER
        + SENSORS
        + textwrap.dedent(
            """
            climate:
              - platform: pool_control
                heater_id: heater
                name: Heater
            """
        )
    )

    for call in (
        "heater->set_temperature_timeout(120000)",
        "heater->set_settle_time(60000)",
        "heater->set_cooldown_time(600000)",
        "heater->set_start_pump(false)",
        "heater->set_min_on_time(180000)",
        "heater->set_min_off_time(180000)",
    ):
        assert call in main, call
    for setter in ("set_heat_deadband", "set_heat_overrun"):
        value = re.search(rf"heater->{setter}\(([0-9.]+)f\)", main)
        assert value is not None
        assert float(value[1]) == pytest.approx(0.5 / 1.8)
    # Without the sensors they need, none of the optional checks are set up
    for setter in (
        "set_return_temperature_sensor",
        "set_max_return_temperature",
        "set_ignition_timeout",
        "set_min_temperature_rise",
        "set_not_heating_fault",
        "set_return_sensor_lost_fault",
        "set_max_heating_time",
        "set_feedback_sensor",
        "set_feedback_timeout",
        "add_on_state_callback",
    ):
        assert setter not in main, setter
    target = re.search(r"set_default_target_temperature\(([0-9.]+)f\)", main)
    assert target is not None
    assert float(target[1]) == pytest.approx((80 - 32) / 1.8)


def test_return_sensor_defaults(generate_body: Callable[[str], str]) -> None:
    """A return sensor alone switches on the limit and the not-heating check."""
    main = generate_body(
        PUMP_A
        + HEATER
        + "      return_temperature_sensor: return_temperature\n"
        + SENSORS
    )

    assert "heater->set_return_temperature_sensor(return_temperature)" in main
    # 104 °F
    assert "heater->set_max_return_temperature(40.0f)" in main
    assert "heater->set_ignition_timeout(300000)" in main
    rise = re.search(r"heater->set_min_temperature_rise\(([0-9.]+)f\)", main)
    assert rise is not None
    assert float(rise[1]) == pytest.approx(2 / 1.8)
    # Not heating is a warning unless it is made a fault
    assert "heater->set_not_heating_fault(false)" in main
    # And so is a return sensor that is lost
    assert "heater->set_return_sensor_lost_fault(false)" in main
    # The limit on continuous heating stays off until it is asked for
    assert "set_max_heating_time" not in main


@pytest.mark.parametrize(
    ("action", "fault"),
    [("warn", "false"), ("fault", "true"), ("FAULT", "true")],
)
def test_return_sensor_lost_action(
    generate_body: Callable[[str], str], action: str, fault: str
) -> None:
    main = generate_body(
        PUMP_A
        + HEATER
        + "      return_temperature_sensor: return_temperature\n"
        + f"      return_sensor_lost_action: {action}\n"
        + SENSORS
    )

    assert f"heater->set_return_sensor_lost_fault({fault})" in main
    # The other action is its own option
    assert "heater->set_not_heating_fault(false)" in main


def test_max_heating_time_needs_no_return_sensor(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(PUMP_A + HEATER + "      max_heating_time: 8h\n" + SENSORS)

    assert "heater->set_max_heating_time(28800000)" in main
    assert "set_return_temperature_sensor" not in main


def test_feedback_sensor_defaults(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        PUMP_A
        + "      feedback_sensor: contactor_a\n"
        + HEATER
        + "      feedback_sensor: flow_a\n"
        + SENSORS
    )

    assert "pump_a->set_feedback_sensor(contactor_a)" in main
    assert "pump_a->set_feedback_timeout(5000)" in main
    assert "heater->set_feedback_sensor(flow_a)" in main
    assert "heater->set_feedback_timeout(5000)" in main


def test_on_state_passes_the_status_text(generate_body: Callable[[str], str]) -> None:
    pump_on_state = (
        "      on_state:\n"
        "        - logger.log:\n"
        '            format: "pump is now %s"\n'
        "            args: [status]\n"
    )
    heater_on_state = (
        "      on_state:\n"
        "        - logger.log: heater changed\n"
        "        - logger.log: heater changed again\n"
    )
    main = generate_body(PUMP_A + pump_on_state + HEATER + heater_on_state + SENSORS)

    assert main.count("pump_a->add_on_state_callback(") == 1
    # The status text reaches the automation as the variable `status`
    assert '"pump is now %s", status' in main
    # A list of actions is one automation
    assert main.count("heater->add_on_state_callback(") == 1


def test_preference_key_of_a_heater_is_its_own(
    generate_body: Callable[[str], str],
) -> None:
    """A heater's saved fault must not land on a pump's saved state."""
    main = generate_body(PUMP_A + HEATER + SENSORS)

    pump_key = re.search(r"pump_a->set_preference_key\((\d+)", main)
    heater_key = re.search(r"heater->set_preference_key\((\d+)", main)
    assert pump_key is not None
    assert heater_key is not None
    assert pump_key[1] != heater_key[1]


def test_preference_keys_differ_per_pump(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        """
        pool_control:
          pumps:
            - id: pump_a
              output: relay_a
            - id: pump_b
              output: relay_b
        """
    )

    keys = re.findall(r"set_preference_key\((\d+)(?:UL)?\)", main)
    assert len(keys) == 2
    assert keys[0] != keys[1]


@pytest.mark.parametrize(
    ("start", "end", "expected"),
    [
        ('"08:00"', '"20:00"', "480, 1200"),
        ('"00:00"', '"24:00"', "0, 1440"),
        ('"6:05"', '"06:06"', "365, 366"),
        # Unquoted, YAML turns these into base 60 numbers, which are the minutes
        ("8:30", "20:15", "510, 1215"),
        ("1:00", "23:59", "60, 1439"),
    ],
)
def test_window_times(
    generate_body: Callable[[str], str], start: str, end: str, expected: str
) -> None:
    main = generate_body(
        f"""
        pool_control:
          time_id: clock_source
          pumps:
            - id: pump_a
              output: relay_a
              schedules:
                - name: Only
                  windows:
                    - start: {start}
                      end: {end}
        """
    )

    assert f"pump_a->add_window(0, {expected}, 60, 127)" in main


def test_windows_may_touch_and_share_times_on_other_days(
    errors: Callable[[str], list[str]],
) -> None:
    assert not errors(
        """
        pool_control:
          time_id: clock_source
          pumps:
            - id: pump_a
              output: relay_a
              schedules:
                - name: Only
                  windows:
                    - start: "08:00"
                      end: "12:00"
                      days_of_week: MON-FRI
                    - start: "12:00"
                      end: "16:00"
                      days_of_week: MON-FRI
                    - start: "08:00"
                      end: "16:00"
                      days_of_week: SAT
                    - start: "08:00"
                      end: "16:00"
                      days_of_week: SUN
        """
    )


# ── Configs that must be rejected ────────────────────────────────────────────


def _pump_with(option: str) -> str:
    return f"""
        pool_control:
          time_id: clock_source
          pumps:
            - id: pump_a
              output: relay_a
              {option}
        """


def _schedule_with(windows: str) -> str:
    indented = textwrap.indent(textwrap.dedent(windows).strip(), " " * 20)
    return f"""
        pool_control:
          time_id: clock_source
          pumps:
            - id: pump_a
              output: relay_a
              schedules:
                - name: Only
                  windows:
{indented}
        """


@pytest.mark.parametrize(
    ("body", "expected"),
    [
        pytest.param(
            """
            pool_control:
              pumps: []
            """,
            "length",
            id="no pumps",
        ),
        pytest.param(
            """
            pool_control:
              pumps:
                - output: relay_a
            """,
            "required key not provided @ data['pool_control']['pumps'][0]['id']",
            id="pump without id",
        ),
        pytest.param(
            """
            pool_control:
              pumps:
                - id: pump_a
            """,
            "required key not provided @ data['pool_control']['pumps'][0]['output']",
            id="pump without output",
        ),
        pytest.param(
            _pump_with("requires: pump_a"),
            "requires itself",
            id="pump requires itself",
        ),
        pytest.param(
            """
            pool_control:
              pumps:
                - id: pump_a
                  output: relay_a
                  requires: pump_c
                - id: pump_b
                  output: relay_b
                  requires: pump_a
                - id: pump_c
                  output: relay_c
                  requires: pump_b
            """,
            "must not form a loop",
            id="three pumps in a loop",
        ),
        pytest.param(
            _pump_with("requires: nothing_by_this_name"),
            "Couldn't find ID 'nothing_by_this_name'",
            id="requires an unknown id",
        ),
        pytest.param(
            _pump_with("requires: relay_b"),
            "relay_b",
            id="requires something that is not a pump",
        ),
        pytest.param(
            """
            pool_control:
              pumps:
                - id: pump_a
                  output: relay_a
                  schedules:
                    - name: Only
                      windows:
                        - start: "08:00"
                          end: "09:00"
            """,
            "set time_id on pool_control",
            id="schedules without a clock",
        ),
        pytest.param(
            _pump_with("not_running_action: explode"),
            "Unknown value 'EXPLODE'",
            id="unknown not_running_action",
        ),
        pytest.param(
            _pump_with("current_on_threshold: 0A"),
            "value must be higher than 0",
            id="zero current threshold",
        ),
        pytest.param(
            _pump_with("max_retries: 11"),
            "value must be at most 10",
            id="too many retries",
        ),
        pytest.param(
            _pump_with("schedule_offset: 60min"),
            "value must be at most",
            id="schedule offset of a full hour",
        ),
        pytest.param(
            _pump_with("schedules: []"),
            "length",
            id="empty schedule list",
        ),
        pytest.param(
            _pump_with("made_up_option: 1"),
            "extra keys not allowed",
            id="unknown pump option",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "10:00"
                  end: "10:00"
                """
            ),
            "must be before",
            id="window of no length",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "22:00"
                  end: "06:00"
                """
            ),
            "cannot cross midnight",
            id="window across midnight",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "08:00"
                  end: "12:00"
                - start: "11:59"
                  end: "14:00"
                """
            ),
            "overlaps window 2",
            id="overlapping windows",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "08:00"
                  end: "12:00"
                  days_of_week: MON-WED
                - start: "09:00"
                  end: "10:00"
                  days_of_week: WED-FRI
                """
            ),
            "on a day they share",
            id="overlapping windows on one shared day",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "24:00"
                  end: "24:00"
                """
            ),
            "no later than 23:59",
            id="start at 24:00",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "08:00"
                  end: "25:00"
                """
            ),
            "no later than 24:00",
            id="end after 24:00",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "08:60"
                  end: "10:00"
                """
            ),
            "Minutes must be 00 to 59",
            id="minute 60",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: 8
                  end: "10:00"
                """
            ),
            "HH:MM",
            id="bare number as a time",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: 8am
                  end: "10:00"
                """
            ),
            "HH:MM",
            id="time in words",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "08:00"
                  end: "10:00"
                  minutes_per_hour: 0
                """
            ),
            "value must be at least 1",
            id="zero minutes per hour",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "08:00"
                  end: "10:00"
                  minutes_per_hour: 61
                """
            ),
            "value must be at most 60",
            id="61 minutes per hour",
        ),
        pytest.param(
            _schedule_with(
                """
                - start: "08:00"
                  end: "10:00"
                  days_of_week: FUNDAY
                """
            ),
            "FUNDAY",
            id="unknown day",
        ),
        pytest.param(
            _schedule_with("[]"),
            "length",
            id="schedule without windows",
        ),
        pytest.param(
            """
            pool_control:
              time_id: clock_source
              pumps:
                - id: pump_a
                  output: relay_a
                  schedules:
                    - name: Same
                      windows:
                        - start: "08:00"
                          end: "09:00"
                    - name: Same
                      windows:
                        - start: "10:00"
                          end: "11:00"
            """,
            "used more than once",
            id="duplicate schedule names",
        ),
        pytest.param(
            PUMP_A
            + """
  heaters:
    - id: heater
      output: relay_d
      temperature_sensor: temperature
"""
            + SENSORS,
            "required key not provided @ data['pool_control']['heaters'][0]['requires']",
            id="heater without a pump",
        ),
        pytest.param(
            """
            pool_control:
              pumps:
                - id: pump_a
                  output: relay_a
              heaters:
                - id: heater
                  output: relay_d
                  requires: pump_a
            """,
            "required key not provided @ data['pool_control']['heaters'][0]['temperature_sensor']",
            id="heater without a temperature sensor",
        ),
        pytest.param(
            PUMP_A + HEATER + "      heat_deadband: -1°F\n" + SENSORS,
            "value must be at least 0",
            id="negative deadband",
        ),
        pytest.param(
            PUMP_A + "      feedback_timeout: 10s\n" + SENSORS,
            "feedback_timeout needs feedback_sensor to be set",
            id="pump feedback timeout without a feedback sensor",
        ),
        pytest.param(
            PUMP_A + HEATER + "      feedback_timeout: 10s\n" + SENSORS,
            "feedback_timeout needs feedback_sensor to be set",
            id="heater feedback timeout without a feedback sensor",
        ),
        pytest.param(
            PUMP_A + HEATER + "      max_return_temperature: 104°F\n" + SENSORS,
            "max_return_temperature needs return_temperature_sensor to be set",
            id="return limit without a return sensor",
        ),
        pytest.param(
            PUMP_A + HEATER + "      ignition_timeout: 3min\n" + SENSORS,
            "ignition_timeout needs return_temperature_sensor to be set",
            id="ignition timeout without a return sensor",
        ),
        pytest.param(
            PUMP_A + HEATER + "      min_temperature_rise: 2°F\n" + SENSORS,
            "min_temperature_rise needs return_temperature_sensor to be set",
            id="minimum rise without a return sensor",
        ),
        pytest.param(
            PUMP_A + HEATER + "      not_heating_action: fault\n" + SENSORS,
            "not_heating_action needs return_temperature_sensor to be set",
            id="not heating action without a return sensor",
        ),
        pytest.param(
            PUMP_A
            + HEATER
            + "      return_temperature_sensor: return_temperature\n"
            + "      not_heating_action: ignore\n"
            + SENSORS,
            "Unknown value 'ignore'",
            id="unknown not heating action",
        ),
        pytest.param(
            PUMP_A + HEATER + "      return_sensor_lost_action: fault\n" + SENSORS,
            "return_sensor_lost_action needs return_temperature_sensor to be set",
            id="return sensor lost action without a return sensor",
        ),
        pytest.param(
            PUMP_A
            + HEATER
            + "      return_temperature_sensor: return_temperature\n"
            + "      return_sensor_lost_action: ignore\n"
            + SENSORS,
            "Unknown value 'ignore'",
            id="unknown return sensor lost action",
        ),
        pytest.param(
            PUMP_A
            + HEATER
            + "      return_temperature_sensor: return_temperature\n"
            + "      min_temperature_rise: -1°F\n"
            + SENSORS,
            "value must be at least 0",
            id="negative minimum rise",
        ),
        pytest.param(
            PUMP_A + HEATER + "      max_heating_time: 30s\n" + SENSORS,
            "value must be at least",
            id="maximum heating time under a minute",
        ),
        pytest.param(
            PUMP_A + "      feedback_sensor: current_a\n" + SENSORS,
            "current_a",
            id="feedback sensor that is not a binary sensor",
        ),
        pytest.param(
            PUMP_A + HEATER + "      return_temperature_sensor: flow_a\n" + SENSORS,
            "flow_a",
            id="return sensor that is not a sensor",
        ),
    ],
)
def test_hub_config_is_rejected(
    errors: Callable[[str], list[str]], body: str, expected: str
) -> None:
    _assert_invalid(errors(body), expected)


# The two sensors every chlorine estimate needs. Any sensor will do for validation.
CHLORINE_SOURCES = "orp_sensor: current_a\nph_sensor: temperature"


def _chlorine(options: str) -> str:
    """A sensor platform entry with a chlorine estimate that has the given options."""
    entry = "sensor:\n  - platform: pool_control\n    estimated_free_chlorine:\n"
    return entry + textwrap.indent(
        f"name: Estimated Free Chlorine\n{options}", "      "
    )


def _with_platform(platform: str) -> str:
    """One pump, one heater, their sensors and the given platform entry.

    An entry for a domain that SENSORS already uses joins that domain's list, as YAML
    does not allow the key twice.
    """
    domain, _, entries = textwrap.dedent(platform).strip().partition(":\n")
    sensors = SENSORS
    if f"\n{domain}:\n" in sensors:
        head, _, tail = sensors.partition(f"\n{domain}:\n")
        this, separator, rest = tail.partition("\nsensor:\n")
        sensors = f"{head}\n{domain}:\n{this}\n{entries}{separator}{rest}"
        return PUMP_A + HEATER + sensors
    return PUMP_A + HEATER + sensors + f"{domain}:\n{entries}\n"


@pytest.mark.parametrize(
    ("platform", "expected"),
    [
        pytest.param(
            """
            select:
              - platform: pool_control
                pump_id: pump_a
                schedule:
                  name: Schedule
            """,
            "has no schedules to select from",
            id="schedule select for a pump without schedules",
        ),
        pytest.param(
            """
            select:
              - platform: pool_control
                pump_id: pump_a
            """,
            "Must contain at least one of",
            id="select entry without entities",
        ),
        pytest.param(
            """
            select:
              - platform: pool_control
                mode:
                  name: Mode
            """,
            "required key not provided @ data['select'][0]['pump_id']",
            id="select without a pump",
        ),
        pytest.param(
            """
            binary_sensor:
              - platform: pool_control
                heater_id: heater
                running:
                  name: Running
            """,
            "Only a pump has a running sensor",
            id="running sensor of a heater",
        ),
        pytest.param(
            """
            binary_sensor:
              - platform: pool_control
                pump_id: pump_a
                heater_id: heater
                problem:
                  name: Problem
            """,
            "pump_id",
            id="binary sensor of both a pump and a heater",
        ),
        pytest.param(
            """
            binary_sensor:
              - platform: pool_control
                problem:
                  name: Problem
            """,
            "Must contain exactly one of",
            id="binary sensor of nothing",
        ),
        pytest.param(
            """
            binary_sensor:
              - platform: pool_control
                pump_id: heater
                problem:
                  name: Problem
            """,
            "heater",
            id="heater id given as a pump",
        ),
        pytest.param(
            """
            text_sensor:
              - platform: pool_control
                status:
                  name: Status
            """,
            "Must contain exactly one of",
            id="status of nothing",
        ),
        pytest.param(
            """
            switch:
              - platform: pool_control
                pump:
                  name: Pump
            """,
            "pump_id is required for the pump switch",
            id="pump switch without a pump",
        ),
        pytest.param(
            """
            switch:
              - platform: pool_control
                pump_id: pump_a
                pump:
                  name: Pump
                  inverted: true
            """,
            "Inverted is not supported",
            id="inverted pump switch",
        ),
        pytest.param(
            """
            button:
              - platform: pool_control
                reset_fault:
                  name: Reset
            """,
            "pump_id or heater_id is required for the fault reset button",
            id="reset button without a pump or heater",
        ),
        pytest.param(
            """
            button:
              - platform: pool_control
                pump_id: pump_a
                heater_id: heater
                reset_fault:
                  name: Reset
            """,
            "heater_id",
            id="reset button for a pump and a heater at once",
        ),
        pytest.param(
            """
            button:
              - platform: template
                name: Test
                on_press:
                  - pool_control.heater.reset_fault: pump_a
            """,
            "pump_a",
            id="heater reset_fault on a pump",
        ),
        pytest.param(
            """
            sensor:
              - platform: pool_control
                pump_id: pump_a
            """,
            "Must contain at least one of",
            id="sensor entry without entities",
        ),
        pytest.param(
            """
            sensor:
              - platform: pool_control
                pump_id: pump_a
                circulating:
                  - name: Circulating
            """,
            "required key not provided @ data['sensor'][3]['circulating'][0]['source_id']",
            id="circulating sensor without a source",
        ),
        pytest.param(
            """
            sensor:
              - platform: pool_control
                runtime_today:
                  name: Runtime Today
            """,
            "pump_id is required for runtime_today",
            id="runtime sensor without a pump",
        ),
        pytest.param(
            """
            sensor:
              - platform: pool_control
                circulating:
                  - name: Circulating
                    source_id: temperature
            """,
            "pump_id is required for circulating",
            id="circulating sensor without a pump",
        ),
        pytest.param(
            """
            sensor:
              - platform: pool_control
                estimated_free_chlorine:
                  name: Estimated Free Chlorine
                  ph_sensor: temperature
            """,
            "required key not provided @ data['sensor'][3]['estimated_free_chlorine']['orp_sensor']",
            id="chlorine estimate without an ORP sensor",
        ),
        pytest.param(
            """
            sensor:
              - platform: pool_control
                estimated_free_chlorine:
                  name: Estimated Free Chlorine
                  orp_sensor: temperature
            """,
            "required key not provided @ data['sensor'][3]['estimated_free_chlorine']['ph_sensor']",
            id="chlorine estimate without a pH sensor",
        ),
        pytest.param(
            _chlorine("orp_sensor: flow_a\nph_sensor: temperature"),
            "flow_a",
            id="chlorine estimate from a binary sensor",
        ),
        pytest.param(
            _chlorine(CHLORINE_SOURCES + "\ncyanuric_acid: -5"),
            "value must be at least 0",
            id="negative cyanuric acid",
        ),
        pytest.param(
            _chlorine(CHLORINE_SOURCES + "\ncyanuric_acid: 400ppm"),
            "value must be at most 300",
            id="too much cyanuric acid",
        ),
        pytest.param(
            _chlorine(CHLORINE_SOURCES + "\ncyanuric_acid: 30%"),
            "Expected cyanuric acid with unit",
            id="cyanuric acid in the wrong unit",
        ),
        pytest.param(
            # 0.7 V, written as volts
            _chlorine(CHLORINE_SOURCES + "\nreference_orp: 0.7"),
            "value must be at least 300",
            id="reference ORP in volts",
        ),
        pytest.param(
            _chlorine(CHLORINE_SOURCES + "\nreference_orp: 1200mV"),
            "value must be at most 1000",
            id="reference ORP too high",
        ),
        pytest.param(
            _chlorine(CHLORINE_SOURCES + "\nslope: 0"),
            "value must be at least 20",
            id="no slope",
        ),
        pytest.param(
            _chlorine(CHLORINE_SOURCES + "\nslope: -80mV"),
            "value must be at least 20",
            id="negative slope",
        ),
        pytest.param(
            _chlorine(CHLORINE_SOURCES + "\nslope: 500"),
            "value must be at most 200",
            id="slope too steep",
        ),
        pytest.param(
            """
            climate:
              - platform: pool_control
                name: Heater
            """,
            "required key not provided @ data['climate'][0]['heater_id']",
            id="climate without a heater",
        ),
        pytest.param(
            """
            climate:
              - platform: pool_control
                name: Heater
                heater_id: pump_a
            """,
            "pump_a",
            id="climate on a pump",
        ),
        pytest.param(
            """
            button:
              - platform: template
                name: Test
                on_press:
                  - pool_control.pump.set_mode:
                      id: pump_a
                      mode: sideways
            """,
            "Unknown value 'SIDEWAYS'",
            id="set_mode to an unknown mode",
        ),
        pytest.param(
            """
            button:
              - platform: template
                name: Test
                on_press:
                  - pool_control.pump.run_for:
                      id: pump_a
            """,
            "required key not provided @ data['button'][0]['on_press'][0]['pool_control.pump.run_for']['duration']",
            id="run_for without a duration",
        ),
        pytest.param(
            """
            button:
              - platform: template
                name: Test
                on_press:
                  - pool_control.pump.reset_fault: heater
            """,
            "heater",
            id="reset_fault on a heater",
        ),
    ],
)
def test_platform_config_is_rejected(
    errors: Callable[[str], list[str]], platform: str, expected: str
) -> None:
    _assert_invalid(errors(_with_platform(platform)), expected)


def test_circulating_sensor_takes_after_its_source(
    tmp_path: Path, generate: Callable[[Path], str]
) -> None:
    """A circulating sensor shows its source's unit and class unless it sets its own."""
    generate(HERE / "config" / "full.yaml")

    sensors = {
        str(conf["id"]): conf
        for entry in CORE.config["sensor"]
        if entry["platform"] == "pool_control"
        for conf in entry.get("circulating", [])
    }
    pool_temperature = sensors["pool_temperature"]
    assert pool_temperature["unit_of_measurement"] == "°C"
    assert pool_temperature["device_class"] == "temperature"
    assert pool_temperature["accuracy_decimals"] == 2
    ph = next(conf for conf in sensors.values() if conf["name"] == "pH")
    assert ph["icon"] == "mdi:ph"
    # Its own setting wins over the source's
    assert ph["accuracy_decimals"] == 1


def test_chlorine_estimate_defaults(generate_body: Callable[[str], str]) -> None:
    """With only its two sensors: no stabilizer, the nominal probe and no pump."""
    main = generate_body(_with_platform(_chlorine("id: chlorine\n" + CHLORINE_SOURCES)))

    assert "chlorine->set_orp_sensor(current_a)" in main
    assert "chlorine->set_ph_sensor(temperature)" in main
    # Without a temperature sensor the estimate assumes 25 °C
    assert "chlorine->set_temperature_sensor" not in main
    assert "chlorine->set_cyanuric_acid(0.0f)" in main
    assert "chlorine->set_reference_orp(700.0f)" in main
    assert "chlorine->set_slope(80.0f)" in main
    # It is not a control input: no pump, heater or hub is handed the estimate
    assert not re.search(r"->\w+\(chlorine\b", main)

    conf = next(
        entry["estimated_free_chlorine"]
        for entry in CORE.config["sensor"]
        if "estimated_free_chlorine" in entry
    )
    assert conf["unit_of_measurement"] == "ppm"
    assert conf["accuracy_decimals"] == 1
    assert conf["state_class"] == "measurement"


def test_chlorine_estimate_takes_plain_numbers_and_units(
    generate_body: Callable[[str], str],
) -> None:
    options = (
        "id: chlorine\n"
        + CHLORINE_SOURCES
        + "\ntemperature_sensor: return_temperature"
        + "\ncyanuric_acid: 35\nreference_orp: 655.5 mV\nslope: 62.5"
    )
    main = generate_body(_with_platform(_chlorine(options)))

    assert "chlorine->set_temperature_sensor(return_temperature)" in main
    assert "chlorine->set_cyanuric_acid(35.0f)" in main
    assert "chlorine->set_reference_orp(655.5f)" in main
    assert "chlorine->set_slope(62.5f)" in main


def test_chlorine_estimate_shares_an_entry_with_a_pump(
    generate_body: Callable[[str], str],
) -> None:
    """The estimate can sit in the entry that has the pump's own sensors."""
    platform = (
        _chlorine("id: chlorine\n" + CHLORINE_SOURCES)
        + "\n    pump_id: pump_a\n    runtime_today:\n      name: Runtime Today\n"
    )
    main = generate_body(_with_platform(platform))

    assert "pump_a->set_runtime_today_sensor(" in main
    assert "chlorine->set_orp_sensor(current_a)" in main


# ── Defaults written twice ───────────────────────────────────────────────────

# A default lives in the schema, which is what a device gets, and again as the starting
# value of a C++ member, which is what the C++ unit tests get. Nothing else ties the two
# together, so each row here does: the variable and setter in the generated code, and
# where the C++ value is written.
_CORE_H = "pool_core.h"
_ADAPTER_H = "pool_control.h"
_DEFAULTS_WRITTEN_TWICE = [
    ("poolcontrol", "set_boot_delay", _CORE_H, "boot_delay_ms_"),
    ("pump_a", "set_prime_timeout", _CORE_H, "prime_timeout_ms_"),
    ("pump_a", "set_loss_timeout", _CORE_H, "loss_timeout_ms_"),
    ("pump_a", "set_retry_delay", _CORE_H, "retry_delay_ms_"),
    ("pump_a", "set_max_retries", _CORE_H, "max_retries_"),
    ("pump_a", "set_unexpected_flow_timeout", _CORE_H, "unexpected_flow_timeout_ms_"),
    (
        "pump_a",
        "set_unexpected_current_timeout",
        _CORE_H,
        "unexpected_current_timeout_ms_",
    ),
    ("pump_a", "set_schedule_offset", _CORE_H, "schedule_offset_"),
    ("pump_a", "set_min_on_time", _CORE_H, "min_on_ms_"),
    ("pump_a", "set_min_off_time", _CORE_H, "PumpCore:min_off_ms_"),
    ("pump_a", "set_feedback_timeout", _CORE_H, "feedback_timeout_ms_"),
    ("pump_a", "set_sensor_timeout", _ADAPTER_H, "sensor_timeout_ms_"),
    ("pump_a", "set_current_on_threshold", _ADAPTER_H, "current_on_threshold_"),
    ("pump_b", "set_lead_time", _CORE_H, "lead_time_ms_"),
    ("pump_b", "set_run_on_time", _CORE_H, "run_on_time_ms_"),
    ("heater", "set_settle_time", _CORE_H, "settle_time_ms_"),
    ("heater", "set_cooldown_time", _CORE_H, "cooldown_time_ms_"),
    ("heater", "set_ignition_timeout", _CORE_H, "ignition_timeout_ms_"),
    ("heater", "set_heat_deadband", _CORE_H, "deadband_"),
    ("heater", "set_heat_overrun", _CORE_H, "overrun_"),
    ("heater", "set_min_temperature_rise", _CORE_H, "min_rise_"),
    ("heater", "set_min_on_time", _CORE_H, "HeaterCore:min_on_ms_"),
    ("heater", "set_min_off_time", _CORE_H, "HeaterCore:min_off_ms_"),
    ("heater", "set_temperature_timeout", _ADAPTER_H, "temperature_timeout_ms_"),
    (
        "circulating",
        "set_settle_time",
        "sensor/circulating_sensor.h",
        "settle_time_ms_",
    ),
    ("chlorine", "set_reference_orp", "sensor/chlorine_core.h", "reference_orp"),
    ("chlorine", "set_slope", "sensor/chlorine_core.h", "slope"),
    ("chlorine", "set_cyanuric_acid", "sensor/chlorine_core.h", "cyanuric_acid"),
]
_NUMBER = r"(-?[0-9]+(?:\.[0-9]+)?)f?"


def _cpp_default(header: str, member: str) -> float:
    """The value a member starts with: `member{value}`, or `Class:member` for one that
    the class sets in its constructor."""
    source = (COMPONENTS / "pool_control" / header).read_text(encoding="utf-8")
    cls, _, name = member.rpartition(":")
    if cls:
        pattern = rf"\b{cls}\(\) \{{[^}}]*this->{name} = {_NUMBER};"
    else:
        pattern = rf"\b{name}\{{{_NUMBER}\}}"
    found = re.findall(pattern, source)
    assert len(found) == 1, f"{member} in {header}: {found}"
    return float(found[0])


def test_cpp_member_defaults_match_the_schema(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        textwrap.dedent(
            """
            pool_control:
              id: poolcontrol
              pumps:
                - id: pump_a
                  output: relay_a
                  current_sensor: current_a
                  feedback_sensor: contactor_a
                - id: pump_b
                  output: relay_b
                  requires: pump_a
              heaters:
                - id: heater
                  output: relay_d
                  requires: pump_a
                  temperature_sensor: temperature
                  return_temperature_sensor: return_temperature
            """
        )
        + SENSORS
        # SENSORS ends with its list of sensors, so this joins that list
        + "  - platform: pool_control\n"
        "    pump_id: pump_a\n"
        "    circulating:\n"
        "      - id: circulating\n"
        "        name: Circulating\n"
        "        source_id: temperature\n"
        "    estimated_free_chlorine:\n"
        "      id: chlorine\n"
        "      name: Estimated Free Chlorine\n"
        "      orp_sensor: current_a\n"
        "      ph_sensor: temperature\n"
    )

    for variable, setter, header, member in _DEFAULTS_WRITTEN_TWICE:
        generated = re.findall(rf"\b{variable}->{setter}\({_NUMBER}\)", main)
        assert len(generated) == 1, f"{variable}->{setter}: {generated}"
        assert float(generated[0]) == pytest.approx(
            _cpp_default(header, member), abs=1e-3
        ), f"{variable}->{setter} against {member} in {header}"
