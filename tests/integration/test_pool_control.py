"""pool_control running as firmware: what the unit tests of its logic cannot show.

Each test starts the firmware built from pool_control.yaml and talks to it over the
native API, as Home Assistant would. They cover the ESPHome side of the component: that
its entities follow the controller and command it, that the relays are written, that the
triggers, actions and conditions work, and that what must survive a restart does.

The decisions themselves (when a pump may start, when a heater must stop) are covered
case by case in tests/components/pool_control; here one case of each is enough.

The firmware's main pump runs all day on its schedule, so it starts by itself after the
boot delay. Times in the firmware are a few seconds, and the controller decides once a
second, so a wait is a second or so longer than the time it waits for.

The schedules use the real clock. The only thing that depends on it is which of two
schedules has nothing today; see idle_schedule().
"""

from __future__ import annotations

import re
import sys
import time

import pytest

pytestmark = pytest.mark.skipif(
    sys.platform == "win32",
    reason="The host platform does not build on Windows; use scripts/run_host_tests.py",
)

# From pool_control.yaml
LEAD_TIME = 2.0
RUN_ON_TIME = 3.0
COOLDOWN_TIME = 4.0
TEMPERATURE_TIMEOUT = 4.0
# The controller decides once a second, so a delay can look this much shorter from outside
TICK = 1.0


def wait_until_running(pool) -> None:
    """The main pump has started on its schedule and the heater may use it."""
    pool.wait_for("Main Status", "Running (schedule)")
    pool.wait_for("Main Running", True)
    pool.wait_for("Heater Status", "Off")


def idle_schedule() -> str:
    """A schedule of the main pump that has no window today or tomorrow.

    The firmware reads the same local clock. "Mondays" only has a window on Monday and
    "Thursdays" only on Thursday, so the one picked here stays empty across midnight,
    whenever in the test that comes.
    """
    # tm_wday: Monday is 0, Sunday is 6
    return "Thursdays" if time.localtime().tm_wday in (6, 0) else "Mondays"


def wait_until_all_off(pool) -> None:
    """Give the main pump a schedule with nothing today and wait until nothing runs.

    The pump stays in Auto, so whatever needs it can still start it.
    """
    pool.wait_for("Main Schedule", "All Day")
    pool.select("Main Schedule", idle_schedule())
    pool.wait_for_all(
        {
            "Main Relay": False,
            "Cleaner Relay": False,
            "Heater Relay": False,
            "Main Status": "Idle",
            "Cleaner Status": "Idle",
            "Heater Status": "Off",
            "Main Running": False,
        }
    )


def start_heating(pool) -> None:
    """Heat mode on with the water below the target: the heater fires."""
    wait_until_running(pool)
    pool.set_climate("Heater", heat=True)
    pool.wait_for_all({"Heater Relay": True, "Heater Status": "Heating"})


# ── Start ────────────────────────────────────────────────────────────────────


def test_every_relay_is_written_off_before_anything_is_decided(pool) -> None:
    wait_until_running(pool)

    written = [line for line in pool.log if "relay written" in line]
    assert [line.split("sim: ")[1] for line in written[:3]] == [
        "main relay written OFF",
        "cleaner relay written OFF",
        "heater relay written OFF",
    ]
    # Nothing starts during the boot delay
    for name in ("Main Status", "Cleaner Status", "Heater Status"):
        # None is the entity before the controller's first decision, a second after the start
        statuses = [status for status in pool.history(name) if status is not None]
        assert statuses[0] == "Controller starting"
    assert pool.events.index(("Main Relay", True)) > pool.events.index(
        ("Main Status", "Controller starting")
    )


def test_entities_show_a_pump_that_runs_on_its_schedule(pool) -> None:
    wait_until_running(pool)

    pool.wait_for_all(
        {
            "Main Relay": True,
            "Main Pump": True,
            "Main Running": True,
            "Main Problem": False,
            "Main Mode": "Auto",
            "Main Schedule": "All Day",
            "Main Runtime Today": 0.0,
            "Condition Main Running": True,
            "Cleaner Relay": False,
            "Cleaner Pump": False,
            "Cleaner Running": False,
            "Cleaner Mode": "Auto",
            "Cleaner Status": "Idle",
            "Heater Relay": False,
            "Heater Problem": False,
            "Service Mode": False,
            "Last Fault": None,
            "Last Warning": None,
        }
    )
    climate = pool.state("Heater")
    assert climate.mode.name == "OFF"
    assert climate.action.name == "OFF"
    assert climate.target_temperature == pytest.approx(28.0)


# ── Commands ─────────────────────────────────────────────────────────────────


def test_mode_select_stops_and_starts_the_pump(pool) -> None:
    wait_until_running(pool)

    pool.select("Main Mode", "Off")
    pool.wait_for_all(
        {
            "Main Mode": "Off",
            "Main Relay": False,
            "Main Pump": False,
            "Main Running": False,
            "Main Status": "Off",
            "Condition Main Running": False,
        }
    )

    pool.select("Main Mode", "On")
    pool.wait_for_all(
        {
            "Main Mode": "On",
            "Main Relay": True,
            "Main Pump": True,
            "Main Running": True,
            "Main Status": "Running (manual)",
        }
    )


def test_pump_switch_overrides_the_schedule(pool) -> None:
    wait_until_running(pool)

    pool.turn_off("Main Pump")
    pool.wait_for_all(
        {"Main Relay": False, "Main Pump": False, "Main Status": "Off (manual)"}
    )
    # The mode is untouched: the override is temporary
    assert pool.state("Main Mode") == "Auto"

    pool.turn_on("Main Pump")
    pool.wait_for_all({"Main Relay": True, "Main Pump": True, "Main Running": True})


def test_schedule_select_decides_when_a_pump_in_auto_runs(pool) -> None:
    wait_until_running(pool)

    pool.select("Main Schedule", idle_schedule())
    pool.wait_for_all(
        {
            "Main Schedule": idle_schedule(),
            "Main Relay": False,
            "Main Status": "Idle",
            "Main Mode": "Auto",
        }
    )

    pool.select("Main Schedule", "All Day")
    pool.wait_for_all({"Main Relay": True, "Main Status": "Running (schedule)"})


def test_pump_switch_starts_a_pump_that_is_idle(pool) -> None:
    wait_until_all_off(pool)

    pool.turn_on("Main Pump")
    pool.wait_for_all(
        {"Main Relay": True, "Main Pump": True, "Main Status": "Running (manual)"}
    )

    pool.turn_off("Main Pump")
    pool.wait_for_all({"Main Relay": False, "Main Pump": False})


def test_pump_switch_cannot_start_a_pump_whose_mode_is_off(pool) -> None:
    wait_until_running(pool)
    pool.select("Main Mode", "Off")
    pool.wait_for_all({"Main Relay": False, "Main Status": "Off"})

    pool.turn_on("Main Pump")
    pool.stays("Main Relay", False, 3.0)
    # The switch shows the relay, not the last command
    assert pool.state("Main Pump") is False


def test_set_mode_action_shows_in_the_select(pool) -> None:
    wait_until_running(pool)

    pool.press("Action Main Mode Off")
    pool.wait_for_all({"Main Mode": "Off", "Main Relay": False})

    pool.press("Action Main Mode On")
    pool.wait_for_all({"Main Mode": "On", "Main Status": "Running (manual)"})


def test_run_for_action_runs_the_pump_for_its_duration(pool) -> None:
    wait_until_all_off(pool)

    pool.press("Action Cleaner Run For")
    pool.wait_for_all({"Cleaner Relay": True, "Cleaner Status": "Running (timed)"})
    pool.wait_for_all({"Cleaner Relay": False, "Cleaner Status": "Idle"})
    pool.wait_for("Main Relay", False)
    # The 6 s count from the relay, not from the command 3 s earlier (a tick and the
    # 2 s wait for the main pump)
    ran_for = pool.when("Cleaner Relay", False) - pool.when("Cleaner Relay", True)
    assert 5.5 < ran_for < 7.5
    # Timed running is not a mode
    assert pool.state("Cleaner Mode") == "Auto"


def test_on_state_trigger_gets_every_status(pool) -> None:
    wait_until_running(pool)
    pool.select("Main Mode", "Off")
    pool.wait_for("Main Status", "Off")
    pool.set_climate("Heater", heat=True)
    pool.wait_for("Heater Status", "Waiting for pump")
    pool.wait_for("Heater On State", "Waiting for pump")
    pool.wait_for("Main On State", "Off")

    assert pool.history("Main On State") == pool.history("Main Status")
    assert pool.history("Heater On State") == pool.history("Heater Status")


# ── Dependencies ─────────────────────────────────────────────────────────────


def test_cleaner_starts_the_main_pump_first_and_leaves_it_running_after(pool) -> None:
    wait_until_all_off(pool)

    pool.select("Cleaner Mode", "On")
    pool.wait_for("Main Status", "Running (downstream demand)")
    pool.wait_for("Cleaner Status", "Waiting for pump")
    pool.wait_for_all({"Cleaner Relay": True, "Cleaner Running": True})
    lead = pool.when("Cleaner Relay", True) - pool.when("Main Running", True)
    assert lead >= LEAD_TIME - TICK / 2

    pool.select("Cleaner Mode", "Off")
    pool.wait_for("Cleaner Relay", False)
    pool.wait_for("Main Status", "Running (run-on)")
    pool.wait_for_all({"Main Relay": False, "Main Status": "Idle"})
    run_on = pool.when("Main Relay", False) - pool.when("Cleaner Relay", False)
    assert run_on >= RUN_ON_TIME - TICK / 2


def test_pump_whose_mode_is_off_is_not_started_by_the_cleaner(pool) -> None:
    wait_until_running(pool)
    pool.select("Main Mode", "Off")
    pool.wait_for("Main Status", "Off")

    pool.select("Cleaner Mode", "On")
    pool.wait_for("Cleaner Status", "Waiting for pump")
    pool.stays("Main Relay", False, 4.0)
    assert pool.state("Cleaner Relay") is False


def test_heater_does_not_start_the_pump(pool) -> None:
    wait_until_all_off(pool)

    pool.set_climate("Heater", heat=True)
    pool.wait_for("Heater Status", "Waiting for pump")
    pool.stays("Main Relay", False, 3.0)
    assert pool.state("Heater Relay") is False

    pool.select("Main Mode", "On")
    pool.wait_for_all({"Heater Relay": True, "Heater Status": "Heating"})
    # Not before the pump had run for the settle time
    assert "Waiting for temperature" in pool.history("Heater Status")


# ── Heater ───────────────────────────────────────────────────────────────────


def test_thermostat_heats_to_the_target_then_keeps_the_pump_for_the_cooldown(
    pool,
) -> None:
    start_heating(pool)
    climate = pool.wait_for("Heater", lambda state: state.action.name == "HEATING")
    assert climate.mode.name == "HEAT"
    assert climate.current_temperature == pytest.approx(25.0)

    pool.set_number("Sim Water Temperature", 29.0)
    pool.wait_for_all({"Heater Relay": False, "Heater Status": "Cooldown"})
    climate = pool.wait_for("Heater", lambda state: state.action.name == "IDLE")
    assert climate.current_temperature == pytest.approx(29.0)

    # The pump may not stop while the heater is still hot
    pool.select("Main Mode", "Off")
    pool.wait_for("Main Status", "Running (heater cooldown)")
    pool.wait_for_all({"Main Relay": False, "Main Status": "Off"})
    cooldown = pool.when("Main Relay", False) - pool.when("Heater Relay", False)
    assert cooldown >= COOLDOWN_TIME - TICK / 2


def test_thermostat_target_decides_whether_the_heater_fires(pool) -> None:
    start_heating(pool)

    pool.set_climate("Heater", target=20.0)
    pool.wait_for("Heater Relay", False)
    assert pool.state("Heater").target_temperature == pytest.approx(20.0)

    pool.set_climate("Heater", target=30.0)
    pool.wait_for_all({"Heater Relay": True, "Heater Status": "Heating"})


def test_water_temperature_that_stops_arriving_stops_the_heater(pool) -> None:
    start_heating(pool)

    pool.turn_on("Sim Water Temperature Silent")
    pool.wait_for_all(
        {
            "Heater Relay": False,
            "Heater Problem": True,
            "Heater Status": "Warning: no temperature",
        }
    )
    assert re.fullmatch(r"\d+ pool_heater no_temperature", pool.state("Last Warning"))

    pool.turn_off("Sim Water Temperature Silent")
    pool.wait_for_all({"Heater Relay": True, "Heater Problem": False})


def test_temperature_readings_that_are_not_numbers_do_not_stop_the_heater(pool) -> None:
    start_heating(pool)
    pool.sleep(2 * TICK)

    # Spread over two seconds, so that the controller decides with such a reading as the
    # latest one from each sensor
    for _ in range(6):
        pool.press("Sim Temperature Glitch")
        pool.sleep(0.35)

    pool.stays("Heater Relay", True, 3.0)
    assert pool.history("Heater Relay").count(True) == 1
    assert pool.state("Heater Status") == "Heating"
    assert pool.state("Heater Problem") is False
    assert pool.state("Last Fault") is None
    assert pool.state("Last Warning") is None


def test_return_water_that_is_too_hot_faults_the_heater_until_it_is_reset(pool) -> None:
    start_heating(pool)

    pool.set_number("Sim Heater Rise", 20.0)
    pool.wait_for_all(
        {
            "Heater Relay": False,
            "Heater Problem": True,
            "Heater Status": "Fault: return temperature too high",
            "Last Fault": "1 pool_heater high_return_temperature",
            "Condition Heater Fault": True,
        }
    )
    # The thermostat still asks for heat; it is the fault that holds the heater off
    climate = pool.wait_for("Heater", lambda state: state.action.name == "IDLE")
    assert climate.mode.name == "HEAT"

    # The water has cooled, but the fault is latched
    pool.set_number("Sim Heater Rise", 5.0)
    pool.stays("Heater Relay", False, 4.0)
    assert pool.state("Heater Status") == "Fault: return temperature too high"

    pool.press("Heater Reset Fault")
    pool.wait_for_all(
        {
            "Heater Relay": True,
            "Heater Problem": False,
            "Heater Status": "Heating",
            "Condition Heater Fault": False,
        }
    )
    # A fault is reported when it happens, not when it is cleared
    assert pool.state("Last Fault") == "1 pool_heater high_return_temperature"


def test_heater_that_does_not_heat_faults_and_heat_mode_off_clears_it(pool) -> None:
    wait_until_running(pool)
    pool.set_number("Sim Heater Rise", 0.0)
    pool.set_climate("Heater", heat=True)
    pool.wait_for("Heater Relay", True)

    pool.wait_for_all(
        {
            "Heater Relay": False,
            "Heater Status": "Fault: not heating",
            "Last Fault": "1 pool_heater not_heating",
        }
    )

    pool.set_climate("Heater", heat=False)
    pool.wait_for_all(
        {
            "Heater Problem": False,
            "Heater Status": "Off",
            "Condition Heater Fault": False,
        }
    )


def test_return_temperature_that_stops_arriving_faults_the_heater(pool) -> None:
    start_heating(pool)
    # The last reading before the silence must be one of the firing heater, or the heater
    # is stopped for not heating before the sensor counts as lost
    pool.sleep(2 * TICK)

    pool.turn_on("Sim Return Temperature Silent")
    silent = time.monotonic()
    pool.wait_for_all(
        {
            "Heater Relay": False,
            "Heater Problem": True,
            "Heater Status": "Fault: sensor lost",
            "Last Fault": "1 pool_heater sensor_lost",
            "Condition Heater Fault": True,
        }
    )
    # Not before the sensor had been silent for the temperature timeout
    assert time.monotonic() - silent >= TEMPERATURE_TIMEOUT - 1.5 * TICK
    # A fault, so no warning came with it
    assert pool.state("Last Warning") is None

    # A reset does nothing while the sensor is still lost: the heater is not fired to find
    # out what is already known
    pool.press("Heater Reset Fault")
    pool.wait_for_log("'pool_heater': fault not reset, its cause is still there")
    pool.stays("Heater Relay", False, 4.0)
    assert pool.state("Heater Status") == "Fault: sensor lost"
    assert pool.history("Heater Relay").count(True) == 1

    # The sensor is back, but the fault is latched
    pool.turn_off("Sim Return Temperature Silent")
    pool.stays("Heater Relay", False, 4.0)
    assert pool.state("Heater Status") == "Fault: sensor lost"

    # And it is saved: this reason is one a restart puts back
    pool.restart()
    pool.wait_for_all(
        {
            "Heater Status": "Fault: sensor lost",
            "Heater Problem": True,
            "Condition Heater Fault": True,
            "Main Running": True,
        }
    )
    pool.stays("Heater Relay", False, 4.0)
    assert True not in pool.history("Heater Relay")

    pool.press("Heater Reset Fault")
    pool.wait_for_all(
        {
            "Heater Relay": True,
            "Heater Problem": False,
            "Heater Status": "Heating",
            "Condition Heater Fault": False,
        }
    )


def test_reset_fault_action_clears_a_heater_fault(pool) -> None:
    start_heating(pool)
    pool.set_number("Sim Heater Rise", 20.0)
    pool.wait_for("Heater Status", "Fault: return temperature too high")
    pool.set_number("Sim Heater Rise", 5.0)
    # A reset is refused until the sensor has reported the cooler water
    pool.sleep(2 * TICK)

    pool.press("Action Heater Reset Fault")
    pool.wait_for_all({"Heater Relay": True, "Heater Problem": False})


def test_contactor_that_does_not_follow_the_relay_is_a_warning(pool) -> None:
    wait_until_running(pool)
    pool.turn_on("Sim Heater Contactor Open")
    pool.set_climate("Heater", heat=True)

    pool.wait_for_all(
        {
            "Heater Problem": True,
            "Heater Status": "Warning: relay state mismatch",
        }
    )
    assert re.fullmatch(r"\d+ pool_heater relay_mismatch", pool.state("Last Warning"))
    # Only a warning: the relay is still asked to close
    assert pool.state("Heater Relay") is True

    pool.turn_off("Sim Heater Contactor Open")
    pool.wait_for_all({"Heater Problem": False, "Heater Status": "Heating"})


# ── Pump problems ────────────────────────────────────────────────────────────


def test_pump_that_is_switched_off_at_the_pump_is_a_warning(pool) -> None:
    wait_until_running(pool)

    pool.turn_on("Sim Main Power Off")
    pool.wait_for_all({"Main Problem": True, "Main Running": False})
    assert pool.state("Main Status").startswith("Warning: no ")
    assert re.fullmatch(r"\d+ main_pump no_(flow|current)", pool.state("Last Warning"))
    # The relay stays closed, so the pump runs again as soon as it has power
    assert pool.state("Main Relay") is True
    assert pool.state("Last Fault") is None

    pool.turn_off("Sim Main Power Off")
    pool.wait_for_all(
        {
            "Main Problem": False,
            "Main Running": True,
            "Main Status": "Running (schedule)",
        }
    )


def test_current_without_flow_stops_the_pump_and_it_retries(pool) -> None:
    wait_until_running(pool)

    pool.turn_on("Sim Main Flow Blocked")
    pool.wait_for_all(
        {
            "Main Relay": False,
            "Main Problem": True,
            "Main Status": "Fault: no flow (will retry)",
            "Last Fault": "1 main_pump no_flow",
        }
    )

    pool.turn_off("Sim Main Flow Blocked")
    pool.wait_for_all(
        {
            "Main Relay": True,
            "Main Running": True,
            "Main Problem": False,
            "Main Status": "Running (schedule)",
        }
    )


def test_flow_without_current_is_a_warning_and_the_pump_keeps_running(pool) -> None:
    wait_until_running(pool)

    # Water flows but the motor draws nothing: one of the two sensors is wrong
    pool.turn_on("Sim Main Flow Stuck")
    pool.turn_on("Sim Main Power Off")
    pool.wait_for_all({"Main Problem": True, "Main Status": "Warning: no current"})
    assert re.fullmatch(r"\d+ main_pump no_current", pool.state("Last Warning"))
    assert pool.state("Main Relay") is True
    assert pool.state("Main Running") is True
    assert pool.state("Last Fault") is None

    pool.turn_off("Sim Main Power Off")
    pool.wait_for_all({"Main Problem": False, "Main Status": "Running (schedule)"})
    assert pool.history("Main Relay").count(True) == 1


def test_current_while_the_pump_is_off_is_a_warning(pool) -> None:
    wait_until_all_off(pool)

    pool.turn_on("Sim Main Current Stuck")
    pool.wait_for_all(
        {"Main Problem": True, "Main Status": "Warning: current while off"}
    )
    assert re.fullmatch(r"\d+ main_pump unexpected_current", pool.state("Last Warning"))
    assert pool.state("Main Relay") is False

    pool.turn_off("Sim Main Current Stuck")
    pool.wait_for_all({"Main Problem": False, "Main Status": "Idle"})


def test_flow_while_the_pump_is_off_is_a_warning(pool) -> None:
    wait_until_all_off(pool)

    pool.turn_on("Sim Main Flow Stuck")
    pool.wait_for_all({"Main Problem": True, "Main Status": "Warning: flow while off"})
    assert re.fullmatch(r"\d+ main_pump unexpected_flow", pool.state("Last Warning"))
    assert pool.state("Main Relay") is False

    pool.turn_off("Sim Main Flow Stuck")
    pool.wait_for_all({"Main Problem": False, "Main Status": "Idle"})


def test_pump_fault_latches_after_its_retries_and_survives_a_restart(pool) -> None:
    wait_until_all_off(pool)
    pool.turn_on("Sim Cleaner Flow Blocked")
    pool.select("Cleaner Mode", "On")

    pool.wait_for("Cleaner Status", "Fault: no flow (will retry)")
    assert pool.state("Last Fault") == "1 cleaner_pump no_flow"
    pool.wait_for_all(
        {
            "Cleaner Status": "Fault: no flow",
            "Cleaner Relay": False,
            "Cleaner Problem": True,
            "Last Fault": "2 cleaner_pump no_flow",
            "Condition Cleaner Fault": True,
        }
    )
    # Nothing asks for the main pump any more
    pool.wait_for("Main Relay", False)

    # The flow would be there now, but nobody has looked at the pump yet
    pool.restart()
    pool.wait_for_all(
        {
            "Cleaner Status": "Fault: no flow",
            "Cleaner Problem": True,
            "Cleaner Mode": "On",
            "Condition Cleaner Fault": True,
        }
    )
    pool.stays("Cleaner Relay", False, 4.0)
    assert True not in pool.history("Cleaner Relay")
    assert True not in pool.history("Main Relay")
    # The fault was reported before the restart; on_fault does not run for it again
    assert pool.state("Last Fault") is None

    pool.press("Cleaner Reset Fault")
    pool.wait_for_all(
        {"Cleaner Relay": True, "Cleaner Running": True, "Cleaner Problem": False}
    )

    # And the reset is saved as well
    pool.restart()
    pool.wait_for_all(
        {"Cleaner Relay": True, "Cleaner Running": True, "Cleaner Problem": False}
    )
    assert "Fault: no flow" not in pool.history("Cleaner Status")


def test_pump_that_waits_to_retry_still_waits_after_a_restart(pool) -> None:
    wait_until_all_off(pool)
    pool.turn_on("Sim Cleaner Flow Blocked")
    pool.select("Cleaner Mode", "On")
    pool.wait_for("Cleaner Status", "Fault: no flow (will retry)")

    # The restart does not wipe the fault and start the pump at once: the wait begins again
    pool.restart()
    pool.wait_for("Cleaner Status", "Fault: no flow (will retry)")
    assert True not in pool.history("Cleaner Relay")
    assert pool.state("Cleaner Problem") is True
    assert pool.state("Last Fault") is None

    # The simulated blockage did not survive the restart, so the retry succeeds
    pool.wait_for_all(
        {"Cleaner Relay": True, "Cleaner Running": True, "Cleaner Problem": False}
    )
    assert pool.state("Last Fault") is None


def test_reset_fault_action_clears_a_pump_fault(pool) -> None:
    wait_until_all_off(pool)
    pool.turn_on("Sim Cleaner Flow Blocked")
    pool.select("Cleaner Mode", "On")
    # Two failed starts with the wait for the retry between them
    pool.wait_for("Cleaner Status", "Fault: no flow", timeout=30.0)
    pool.turn_off("Sim Cleaner Flow Blocked")

    pool.press("Action Cleaner Reset Fault")
    pool.wait_for_all(
        {
            "Cleaner Relay": True,
            "Cleaner Running": True,
            "Cleaner Problem": False,
            "Condition Cleaner Fault": False,
        }
    )


# ── Safety ───────────────────────────────────────────────────────────────────


def test_interlock_opens_every_relay(pool) -> None:
    start_heating(pool)

    pool.turn_on("Sim Emergency Stop")
    pool.wait_for_all(
        {
            "Main Relay": False,
            "Heater Relay": False,
            "Main Status": "Interlock",
            "Heater Status": "Interlock",
        }
    )
    # The heater first
    assert pool.when("Heater Relay", False) <= pool.when("Main Relay", False)

    pool.turn_off("Sim Emergency Stop")
    pool.wait_for_all({"Main Relay": True, "Heater Relay": True})


def test_service_mode_stops_everything_and_survives_a_restart(pool) -> None:
    start_heating(pool)

    pool.turn_on("Service Mode")
    pool.wait_for_all(
        {
            "Service Mode": True,
            "Main Relay": False,
            "Heater Relay": False,
            "Main Status": "Service mode",
            "Cleaner Status": "Service mode",
            "Heater Status": "Service mode",
        }
    )

    pool.restart()
    pool.wait_for_all({"Service Mode": True, "Main Status": "Service mode"})
    pool.stays("Main Relay", False, 4.0)
    assert True not in pool.history("Main Relay")

    pool.turn_off("Service Mode")
    pool.wait_for_all(
        {"Service Mode": False, "Main Relay": True, "Main Status": "Running (schedule)"}
    )


@pytest.mark.parametrize("button", ["Stop All", "Action Stop All"])
def test_stop_all_opens_every_relay_at_once_and_turns_everything_off(
    pool, button: str
) -> None:
    start_heating(pool)
    pool.select("Cleaner Mode", "On")
    pool.wait_for("Cleaner Relay", True)

    pool.press(button)
    pool.wait_for_all(
        {
            "Main Relay": False,
            "Cleaner Relay": False,
            "Heater Relay": False,
            "Main Mode": "Off",
            "Cleaner Mode": "Off",
            "Main Pump": False,
            "Cleaner Pump": False,
            "Main Status": "Off",
            "Cleaner Status": "Off",
            "Heater Status": "Off",
        }
    )
    # No run-on and no cooldown: this is the button for when something is wrong
    assert pool.when("Main Relay", False) - pool.when("Heater Relay", False) < TICK / 2
    climate = pool.wait_for("Heater", lambda state: state.mode.name == "OFF")
    assert climate.action.name == "OFF"

    # And it stays stopped
    pool.stays("Main Relay", False, 3.0)


def test_relays_are_written_again_from_time_to_time(pool) -> None:
    wait_until_running(pool)
    first = pool.count_log("main relay written ON")

    # Every ten ticks, whether or not anything changed
    pool.sleep(12.0)
    assert pool.count_log("main relay written ON") > first
    assert pool.count_log("heater relay written OFF") > 1
    assert pool.history("Main Relay") == [False, True]


def test_shutdown_opens_the_heater_relay_then_the_pump_relays(pool) -> None:
    start_heating(pool)
    before = len(pool.log)

    pool.stop()
    written = [
        line.split("sim: ")[1] for line in pool.log[before:] if "relay written" in line
    ]
    assert written == [
        "heater relay written OFF",
        "cleaner relay written OFF",
        "main relay written OFF",
    ]
    assert any("shutting down without cooldown" in line for line in pool.log[before:])


# ── Saved settings ───────────────────────────────────────────────────────────


def test_modes_and_the_schedule_survive_a_restart(pool) -> None:
    wait_until_running(pool)
    pool.select("Main Mode", "Off")
    pool.select("Main Schedule", "Thursdays")
    pool.select("Cleaner Mode", "Off")
    pool.wait_for_all(
        {"Main Mode": "Off", "Main Schedule": "Thursdays", "Cleaner Mode": "Off"}
    )

    pool.restart()
    pool.wait_for_all(
        {
            "Main Mode": "Off",
            "Main Schedule": "Thursdays",
            "Cleaner Mode": "Off",
            "Main Status": "Off",
            "Cleaner Status": "Off",
        }
    )
    assert True not in pool.history("Main Relay")


def test_heater_fault_and_the_thermostat_survive_a_restart(pool) -> None:
    start_heating(pool)
    pool.set_climate("Heater", target=30.0)
    pool.set_number("Sim Heater Rise", 20.0)
    pool.wait_for("Heater Status", "Fault: return temperature too high")

    pool.restart()
    pool.wait_for_all(
        {
            "Heater Status": "Fault: return temperature too high",
            "Heater Problem": True,
            "Condition Heater Fault": True,
            "Main Running": True,
        }
    )
    climate = pool.state("Heater")
    assert climate.mode.name == "HEAT"
    assert climate.target_temperature == pytest.approx(30.0)
    pool.stays("Heater Relay", False, 4.0)
    assert True not in pool.history("Heater Relay")
    # The fault was reported before the restart; on_fault does not run for it again
    assert pool.state("Last Fault") is None

    pool.press("Heater Reset Fault")
    pool.wait_for_all({"Heater Relay": True, "Heater Problem": False})


# ── Sensors ──────────────────────────────────────────────────────────────────


def test_circulating_sensor_only_follows_its_source_while_the_pump_runs(pool) -> None:
    wait_until_running(pool)
    pool.wait_for("Pool Temperature", pytest.approx(25.0))

    pool.select("Main Mode", "Off")
    pool.wait_for("Main Running", False)
    pool.set_number("Sim Water Temperature", 31.0)
    # The water in the pipe says nothing about the pool now
    pool.stays("Pool Temperature", pytest.approx(25.0), 3.0)

    pool.select("Main Mode", "On")
    pool.wait_for("Pool Temperature", pytest.approx(31.0))


def test_circulating_sensor_loses_its_value_when_its_source_fails_in_moving_water(
    pool,
) -> None:
    wait_until_running(pool)
    pool.wait_for("Pool Temperature", pytest.approx(25.0))

    # The probe stops giving readings and reports that it has none
    pool.turn_on("Sim Water Temperature Silent")
    pool.sleep(2 * TICK)
    pool.press("Sim Temperature Glitch")
    pool.wait_for("Pool Temperature", None)

    # Its next reading is passed on again
    pool.set_number("Sim Water Temperature", 27.0)
    pool.turn_off("Sim Water Temperature Silent")
    pool.wait_for("Pool Temperature", pytest.approx(27.0))

    # With the pump off the source is not believed, whatever it says: the value stays
    pool.select("Main Mode", "Off")
    pool.wait_for("Main Running", False)
    pool.turn_on("Sim Water Temperature Silent")
    pool.sleep(2 * TICK)
    pool.press("Sim Temperature Glitch")
    pool.stays("Pool Temperature", pytest.approx(27.0), 3.0)


# The expected estimates are the hand-checked values of the unit tests in
# tests/components/pool_control/chlorine_test.cpp.


def test_chlorine_estimate_follows_orp_ph_and_temperature(pool) -> None:
    # 700 mV at pH 7.5 and 25 °C, no stabilizer
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.1919, abs=0.001))

    # One slope (80 mV) down is a tenth of the hypochlorous acid
    pool.set_number("Sim ORP", 620)
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.01919, abs=0.0002))
    pool.set_number("Sim ORP", 700)

    # The same ORP at a higher pH means more chlorine
    pool.set_number("Sim pH", 8.0)
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.3906, abs=0.001))
    pool.set_number("Sim pH", 7.5)

    # And so does warmer water, a little
    pool.set_number("Sim Water Temperature", 35.0)
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.2089, abs=0.001))


def test_chlorine_estimate_uses_the_stabilizer_and_the_calibration(pool) -> None:
    # 30 ppm of cyanuric acid, and a probe that reads 20 mV high: 680 mV here is the
    # 660 mV of the unit test
    pool.set_number("Sim ORP", 680)
    pool.wait_for("Estimated Free Chlorine Stabilized", pytest.approx(2.214, abs=0.01))
    # More than twenty times the estimate for the same water without stabilizer
    plain = pool.wait_for("Estimated Free Chlorine", pytest.approx(0.1079, abs=0.001))
    assert pool.state("Estimated Free Chlorine Stabilized") > 20 * plain

    # It has no temperature sensor and assumes 25 °C
    pool.set_number("Sim Water Temperature", 35.0)
    pool.wait_for("Estimated Free Chlorine", lambda state: state > plain * 1.05)
    pool.stays(
        "Estimated Free Chlorine Stabilized", pytest.approx(2.214, abs=0.01), 3.0
    )


def test_chlorine_estimate_is_withdrawn_for_an_impossible_reading(pool) -> None:
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.1919, abs=0.001))
    pool.wait_for("Estimated Free Chlorine Stabilized", lambda state: state is not None)

    # A probe that reads pH 9.5 has failed or is not calibrated
    pool.set_number("Sim pH", 9.5)
    pool.wait_for_all(
        {"Estimated Free Chlorine": None, "Estimated Free Chlorine Stabilized": None}
    )
    first = len(pool.history("Estimated Free Chlorine"))
    pool.sleep(3.0)
    # Said once, not with every reading
    assert len(pool.history("Estimated Free Chlorine")) == first

    pool.set_number("Sim pH", 7.5)
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.1919, abs=0.001))

    pool.set_number("Sim ORP", 1050)
    pool.wait_for("Estimated Free Chlorine", None)
    pool.set_number("Sim ORP", 700)
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.1919, abs=0.001))


def test_chlorine_estimate_keeps_its_value_when_a_probe_goes_quiet(pool) -> None:
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.1919, abs=0.001))

    # A circulating source stops publishing whenever the pump is off, so silence is not
    # a failure: the last pH is used with the readings that still arrive
    pool.turn_on("Sim pH Silent")
    pool.sleep(2.0)
    pool.set_number("Sim pH", 8.0)
    pool.stays("Estimated Free Chlorine", pytest.approx(0.1919, abs=0.001), 3.0)

    pool.turn_off("Sim pH Silent")
    pool.wait_for("Estimated Free Chlorine", pytest.approx(0.3906, abs=0.001))


def test_chlorine_estimate_reports_its_configuration(pool) -> None:
    pool.wait_for_log("Cyanuric Acid: 30 ppm")
    pool.wait_for_log("Reference ORP: 720 mV")
    pool.wait_for_log(r"Temperature: 25 °C \(no sensor\)")
    pool.wait_for_log("Temperature Sensor: ")


# ── With everything optional left out ────────────────────────────────────────


def test_firmware_without_a_heater_or_sensors_builds_and_runs_its_pump(
    bare_pool,
) -> None:
    # Nothing asks for the pump: no schedule, and the relay is written off at the start
    bare_pool.wait_for("Pump", False)
    bare_pool.wait_for_log("sim: pump relay written OFF")

    bare_pool.turn_on("Pump")
    bare_pool.wait_for("Pump", True)
    bare_pool.wait_for_log("sim: pump relay written ON")

    bare_pool.turn_off("Pump")
    bare_pool.wait_for("Pump", False)
