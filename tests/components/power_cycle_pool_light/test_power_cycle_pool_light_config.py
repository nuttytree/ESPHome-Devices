"""Configuration and code generation tests for power_cycle_pool_light.

These run ESPHome's own validation and code generation on small configs, in process, so
they need the esphome package but no toolchain. The power cycle logic has its own C++
tests next to this file.

Run with: pytest tests/components/power_cycle_pool_light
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

# What every generated config starts with. The output is only there to be referred to
# by id.
BASE = f"""
esphome:
  name: power-cycle-pool-light-test
host:
external_components:
  - source:
      type: local
      path: {COMPONENTS.as_posix()}
    components: [power_cycle_pool_light]
logger:
api:
  custom_services: true
output:
  - platform: template
    id: relay
    type: binary
    write_action:
      - logger.log: relay
"""

# A light with every required key, which tests extend or break one key at a time. The
# output_id makes the generated C++ easy to match.
LIGHT = """
light:
  - platform: power_cycle_pool_light
    id: pool_lights
    output_id: pool_out
    name: "Pool Lights"
    output: relay
    min_off_time: 5.5s
    colors:
      - "Red"
      - "Blue"
      - "Green"
    reset_sequence:
      - state: "off"
        duration: 5.5s
      - state: "on"
        duration: 250ms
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


def _assert_invalid(found: list[str], expected: str) -> None:
    assert found, f"The config is valid, expected an error with '{expected}'"
    assert any(expected in error for error in found), found


def _replace(old: str, new: str) -> str:
    """LIGHT with one piece of it replaced."""
    assert old in LIGHT, old
    return LIGHT.replace(old, new)


# ── Configs that must validate and generate ──────────────────────────────────


def test_minimal_config(generate_body: Callable[[str], str]) -> None:
    main = generate_body(LIGHT)

    assert "new(pool_lights) light::LightState(pool_out)" in main
    assert "pool_out->set_output(relay)" in main
    assert "pool_out->set_color_count(3)" in main
    assert "pool_out->set_min_off_time(5500)" in main
    assert "pool_out->init_reset_steps(2)" in main
    assert "pool_out->add_reset_step(false, 5500)" in main
    assert "pool_out->add_reset_step(true, 250)" in main


def test_color_change_time_defaults_to_200ms(
    generate_body: Callable[[str], str],
) -> None:
    assert "pool_out->set_color_change_time(200)" in generate_body(LIGHT)


def test_color_change_time_is_set(generate_body: Callable[[str], str]) -> None:
    main = generate_body(LIGHT + "    color_change_time: 1s\n")
    assert "pool_out->set_color_change_time(1000)" in main


def test_colors_become_effects_in_order(generate_body: Callable[[str], str]) -> None:
    main = generate_body(LIGHT)

    effects = [
        line.split("PowerCyclePoolLightEffect(")[1].split(")")[0]
        for line in main.splitlines()
        if "power_cycle_pool_light::PowerCyclePoolLightEffect(" in line
    ]
    # Effect 1 is the first color, which is how the C++ tracks the current color
    assert effects == ['"Red"', '"Blue"', '"Green"']
    assert "pool_lights->add_effects(light_effects, 3)" in main


def test_reset_steps_keep_their_order(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        _replace(
            """      - state: "on"
        duration: 250ms
""",
            """      - state: "on"
        duration: 250ms
      - state: "off"
        duration: 300ms
      - state: true
        duration: 1min
""",
        )
    )

    calls = [
        line.strip()
        for line in main.splitlines()
        if "add_reset_step(" in line or "init_reset_steps(" in line
    ]
    assert calls == [
        "pool_out->init_reset_steps(4);",
        "pool_out->add_reset_step(false, 5500);",
        "pool_out->add_reset_step(true, 250);",
        "pool_out->add_reset_step(false, 300);",
        "pool_out->add_reset_step(true, 60000);",
    ]


def test_reset_sequence_may_be_a_single_step(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        _replace(
            """    reset_sequence:
      - state: "off"
        duration: 5.5s
      - state: "on"
        duration: 250ms
""",
            """    reset_sequence:
      state: "off"
      duration: 10s
""",
        )
    )
    assert "pool_out->init_reset_steps(1)" in main
    assert "pool_out->add_reset_step(false, 10000)" in main


def test_two_colors_are_enough(generate_body: Callable[[str], str]) -> None:
    main = generate_body(
        _replace(
            """      - "Red"
      - "Blue"
      - "Green"
""",
            """      - "Red"
      - "Blue"
""",
        )
    )
    assert "pool_out->set_color_count(2)" in main


def test_255_colors_are_allowed(generate_body: Callable[[str], str]) -> None:
    colors = "".join(f'      - "Color {i}"\n' for i in range(255))
    main = generate_body(
        _replace(
            """      - "Red"
      - "Blue"
      - "Green"
""",
            colors,
        )
    )
    assert "pool_out->set_color_count(255)" in main
    assert "pool_lights->add_effects(light_effects, 255)" in main


def test_zero_min_off_time_is_allowed(generate_body: Callable[[str], str]) -> None:
    main = generate_body(_replace("min_off_time: 5.5s", "min_off_time: 0s"))
    assert "pool_out->set_min_off_time(0)" in main


def test_standard_light_options_are_accepted(
    generate_body: Callable[[str], str],
) -> None:
    main = generate_body(
        LIGHT
        + """    restore_mode: ALWAYS_ON
    on_turn_on:
      - logger.log: "turned on"
"""
    )
    # ALWAYS_ON replaces the default restore with a callback that turns the light on
    assert "pool_lights->set_state_callback(" in main
    assert "turned on" in main


def test_device_config_generates(generate_body: Callable[[str], str]) -> None:
    """The light block of devices/pool-lights.yaml, with its eight TREO colors."""
    main = generate_body(
        """
        light:
          - platform: power_cycle_pool_light
            id: pool_lights
            output_id: pool_out
            name: "Pool Lights"
            output: relay
            colors:
              - "Slow Change"
              - "White"
              - "Blue"
              - "Green"
              - "Red"
              - "Amber"
              - "Magenta"
              - "Fast Change"
            min_off_time: 5.5s
            color_change_time: 200ms
            reset_sequence:
              - state: "off"
                duration: 5.5s
              - state: "on"
                duration: 250ms
              - state: "off"
                duration: 250ms
              - state: "on"
                duration: 250ms
              - state: "off"
                duration: 250ms
              - state: "on"
                duration: 250ms
              - state: "off"
                duration: 5.5s
        """
    )
    assert "pool_out->set_color_count(8)" in main
    assert "pool_out->init_reset_steps(7)" in main
    assert main.count("pool_out->add_reset_step(") == 7
    assert 'PowerCyclePoolLightEffect("Slow Change")' in main
    assert 'PowerCyclePoolLightEffect("Fast Change")' in main


# ── Configs that must be rejected ────────────────────────────────────────────


def _without(key: str) -> str:
    """LIGHT without the line, or block, that starts with `key`."""
    lines = LIGHT.splitlines(keepends=True)
    out: list[str] = []
    skipping = False
    for line in lines:
        if line.startswith(f"    {key}:"):
            skipping = True
            continue
        if skipping and line.startswith("      "):
            continue
        skipping = False
        out.append(line)
    return "".join(out)


@pytest.mark.parametrize(
    ("body", "expected"),
    [
        pytest.param(
            _without("output"), "required key not provided", id="missing-output"
        ),
        pytest.param(
            _without("colors"), "required key not provided", id="missing-colors"
        ),
        pytest.param(
            _without("reset_sequence"),
            "required key not provided",
            id="missing-reset-sequence",
        ),
        pytest.param(
            _without("min_off_time"),
            "required key not provided",
            id="missing-min-off-time",
        ),
        pytest.param(
            _replace(
                """      - "Red"
      - "Blue"
      - "Green"
""",
                """      - "Red"
""",
            ),
            "at least 2",
            id="one-color",
        ),
        pytest.param(
            _replace(
                """      - "Red"
      - "Blue"
      - "Green"
""",
                "".join(f'      - "Color {i}"\n' for i in range(256)),
            ),
            "at most 255",
            id="256-colors",
        ),
        pytest.param(
            _replace('      - "Green"\n', '      - "red"\n'),
            "Duplicate color name 'red'",
            id="duplicate-color-ignoring-case",
        ),
        pytest.param(
            _replace('      - "Green"\n', "      - 5\n"),
            "string",
            id="color-not-a-string",
        ),
        pytest.param(
            LIGHT
            + """    effects:
      - strobe:
""",
            "cannot be customized",
            id="effects",
        ),
        pytest.param(
            _replace(
                """    reset_sequence:
      - state: "off"
        duration: 5.5s
      - state: "on"
        duration: 250ms
""",
                "    reset_sequence: []\n",
            ),
            "at least 1",
            id="empty-reset-sequence",
        ),
        pytest.param(
            _replace('      - state: "on"\n', '      - state: "maybe"\n'),
            "boolean",
            id="reset-state-not-boolean",
        ),
        pytest.param(
            _replace('      - state: "on"\n', "      - \n"),
            "required key not provided",
            id="reset-step-without-state",
        ),
        pytest.param(
            _replace("        duration: 250ms\n", ""),
            "required key not provided",
            id="reset-step-without-duration",
        ),
        pytest.param(
            _replace("        duration: 250ms\n", "        duration: -250ms\n"),
            "value must be at least 0s",
            id="negative-reset-duration",
        ),
        pytest.param(
            _replace("        duration: 250ms\n", "        duration: soon\n"),
            "Unknown value 'soon'",
            id="reset-duration-not-a-time",
        ),
        pytest.param(
            _replace("min_off_time: 5.5s", "min_off_time: -1s"),
            "value must be at least 0s",
            id="negative-min-off-time",
        ),
        pytest.param(
            LIGHT + "    color_change_time: -1ms\n",
            "value must be at least 0s",
            id="negative-color-change-time",
        ),
        pytest.param(
            _replace("output: relay", "output: missing_relay"),
            "Couldn't find ID 'missing_relay'",
            id="unknown-output",
        ),
        pytest.param(
            LIGHT + "    gamma_correct: 2.8\n",
            "extra keys not allowed",
            id="non-binary-light-option",
        ),
    ],
)
def test_config_is_rejected(
    errors: Callable[[str], list[str]], body: str, expected: str
) -> None:
    _assert_invalid(errors(body), expected)


def test_without_helper_removes_whole_blocks() -> None:
    """Guard the helper the rejection cases rely on."""
    assert "colors:" not in _without("colors")
    assert '"Red"' not in _without("colors")
    assert "reset_sequence:" in _without("colors")
    assert "duration:" not in _without("reset_sequence")
