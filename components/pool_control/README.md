# Pool Control
## Overview
Pool Control runs a pool's pumps and heaters: schedules, manual control, the order things must start and stop in, and the checks that stop equipment when something is wrong. It replaces the older [Pool Controller](../pool_controller/README.md) component.

It works with as little as one pump on one relay, and uses whatever else is there: flow switches, current sensors, a clock, more pumps, a heater. Every decision is made on the device, so the pool keeps running without Home Assistant or WiFi.

The design, with the reasoning behind each behavior, is in [docs/pool/pool_control-design.md](../../docs/pool/pool_control-design.md).

> **Status:** the control logic is covered by unit tests, the configuration and generated code by config tests, and the running firmware by host tests against a simulated pool, but the component has not yet run on hardware.

## How it behaves
- **Modes.** Each pump is `Off`, `Auto` or `On`. In `Auto` it follows its selected schedule. The pump switch overrides the schedule only until the schedule next changes state, so a pump switched on by hand does not stay on for days.
- **Schedules.** A schedule is a list of time windows. Inside a window the pump runs for the first `minutes_per_hour` minutes of every clock hour, so a restart never repeats or skips run time and nothing is written to flash to keep track.
- **Dependencies.** A pump or heater can require another pump. The upstream pump is started first and held on until the downstream equipment has stopped: `lead_time` and `run_on_time` for a pump, `settle_time` and `cooldown_time` for a heater.
- **Running proof.** A pump is "running" when its flow switch says so; without a flow switch, when its current sensor reads above the threshold; without either, when its relay is on.
- **Faults.** A pump that is on but not proven running raises a warning or, with `not_running_action: fault`, is stopped. With both a flow switch and a current sensor, current without flow is always a fault: the pump is running dry. The other way round, flow without current, is only a warning and the pump keeps running: water is moving, so either the flow switch is stuck or the current sensor measures nothing. A fault is retried after `retry_delay`, up to `max_retries` times, then latches until it is reset. A fault survives a restart: a latched one stays latched, and one that was waiting to retry waits again for `retry_delay` with the retries it had already used. A reset does nothing while the cause of the fault can still be seen with the equipment off: a current sensor that is still lost, a heater's return sensor that is still lost, or return water that is still above the limit. Switching the equipment on would only fault it again, so the fault stays until the cause is gone, and a retry waits in the same way.
- **Heaters.** A heater only fires while its pump is proven running and has run for `settle_time`, so the temperature it acts on is the pool's and not that of water standing in the pipe. After it stops, the pump is held on for `cooldown_time`. By default a heater waits for the pump; with `start_pump: true` it starts the pump itself.
- **Heater faults.** With a sensor in the water leaving the heater (`return_temperature_sensor`), the heater stops with a fault when that water is hotter than `max_return_temperature`, and when it has fired for `ignition_timeout` and the water comes back no warmer (out of gas, the heater's own lockout) a warning is raised or, with `not_heating_action: fault`, the heater is stopped. Without a reading from that sensor neither check works: a heater that fires without one raises a warning or, with `return_sensor_lost_action: fault`, is stopped. `max_heating_time` stops a heater that has fired without a break for too long. A heater fault is not retried: it latches until it is reset or the heater is switched off, and it survives a restart. The pump still runs the cooldown.
- **Relay feedback.** A pump or heater can be given a `feedback_sensor`: an auxiliary contact on its contactor, or any input that shows what the relay is really doing. When it disagrees with the relay for `feedback_timeout`, a warning is raised: the relay did not close, or it did not open. ESPHome outputs do not report a failed write, so this is how a failed relay is detected.
- **Safety.** Every relay is off at boot and stays off for `boot_delay`. Interlocks stop equipment while a binary sensor is on (or has no state). Service mode stops everything and blocks every start, and survives a restart. Relays are written again every 10 seconds, so an output that missed a write recovers.

## Example YAML Configuration
One pump on a timer:
```yaml
pool_control:
  time_id: my_time
  pumps:
    - id: pump
      output: pump_relay
      schedules:
        - name: Normal
          windows:
            - start: "08:00"
              end: "20:00"

switch:
  - platform: pool_control
    pump_id: pump
    pump:
      name: Pool Pump
```

Two pumps and a heater, with sensors:
```yaml
pool_control:
  time_id: my_time
  on_fault:
    - logger.log:
        format: "%s stopped by a fault: %s"
        args: [device, reason]
  pumps:
    - id: main_pump
      output: main_pump_relay
      flow_sensor: main_pump_flow
      current_sensor: main_pump_current
      schedules:
        - name: Normal
          windows:
            - start: "04:00"
              end: "06:00"
            - start: "06:00"
              end: "18:00"
              minutes_per_hour: 40
              days_of_week: MON-FRI
    - id: cleaner_pump
      output: cleaner_pump_relay
      requires:
        pump: main_pump
        lead_time: 5s
        run_on_time: 5s
      flow_sensor: cleaner_pump_flow
  heaters:
    - id: heater
      output: heater_relay
      requires: main_pump
      temperature_sensor: water_temperature

select:
  - platform: pool_control
    pump_id: main_pump
    mode:
      name: Mode
    schedule:
      name: Schedule

binary_sensor:
  - platform: pool_control
    pump_id: main_pump
    running:
      name: Running
    problem:
      name: Problem

text_sensor:
  - platform: pool_control
    pump_id: main_pump
    status:
      name: Status

button:
  - platform: pool_control
    pump_id: main_pump
    reset_fault:
      name: Reset Fault

sensor:
  - platform: pool_control
    pump_id: main_pump
    runtime_today:
      name: Runtime Today
    circulating:
      - id: pool_ph
        name: pH
        source_id: ph_raw
      - id: pool_orp
        name: ORP
        source_id: orp_raw
    estimated_free_chlorine:
      name: Estimated Free Chlorine
      orp_sensor: pool_orp
      ph_sensor: pool_ph
      cyanuric_acid: 40ppm

climate:
  - platform: pool_control
    heater_id: heater
    name: Heater
```

A complete device config is in [pool-controller.yaml](../../devices/pool-controller.yaml).

## Configuration Options
### `pool_control`
- **time_id** (Optional, ID): The time source. Required when any pump has schedules.
- **boot_delay** (Optional, time, default `30s`): How long every relay stays off after boot.
- **interlocks** (Optional, list of binary sensor IDs): While any is on, or has no state yet, everything is stopped.
- **pumps** (Required, list): The pumps, see below.
- **heaters** (Optional, list): The heaters, see below.
- **on_fault** (Optional, automation): Runs when a pump or heater is stopped by a fault. `device` and `reason` are available as strings. It does not run again for a fault that is put back after a restart.
- **on_warning** (Optional, automation): Runs when a warning is raised, with the same variables.

### Pump
- **id** (Required, ID): Names the pump. It is also the name used in the log and passed to `on_fault`.
- **output** (Required, ID): The binary output of the pump's relay.
- **requires** (Optional): Another pump that must be running for this one to run. Either the pump's ID, or:
  - **pump** (Required, ID): The pump this one needs.
  - **lead_time** (Optional, time, default `5s`): How long the required pump must have been running before this one starts.
  - **run_on_time** (Optional, time, default `5s`): How long the required pump keeps running after this one stops.
- **flow_sensor** (Optional, ID): A binary sensor that is on while water flows.
- **current_sensor** (Optional, ID): A sensor of the pump's current.
- **current_on_threshold** (Optional, current, default `0.5A`): The current at or above which the pump counts as running.
- **sensor_timeout** (Optional, time, default `30s`): A current sensor that has not published for this long counts as lost.
- **not_running_action** (Optional, default `warn`): `warn` or `fault`: what to do when the pump is on but not proven running.
- **prime_timeout** (Optional, time, default `30s`): How long a pump may take to prove it is running after it starts.
- **loss_timeout** (Optional, time, default `5s`): How long a running pump may lose its proof before it counts as not running.
- **retry_delay** (Optional, time, default `5min`): How long a pump stopped by a fault waits before it tries again.
- **max_retries** (Optional, integer, default `2`): How many times a fault is retried before it latches.
- **unexpected_flow_timeout** (Optional, time, default `30s`): How long water may keep flowing after the relay opens before a warning is raised. Water coasts on for a while after the motor stops.
- **unexpected_current_timeout** (Optional, time, default `30s`): How long the motor may keep drawing current after the relay opens before a warning is raised. Current stops at once when the contactor opens, so this can be much shorter than the flow timeout; leave room for the current sensor's update interval.
- **min_on_time** (Optional, time, default `0s`) and **min_off_time** (Optional, time, default `60s`): Limits on how fast the relay may cycle. A fault, an interlock or service mode stops the pump at once regardless.
- **interlocks** (Optional, list of binary sensor IDs): As on the hub, for this pump only.
- **feedback_sensor** (Optional, ID): A binary sensor that is on while the pump's relay or contactor is closed.
- **feedback_timeout** (Optional, time, default `5s`): How long the feedback sensor may disagree with the relay before a warning is raised.
- **on_state** (Optional, automation): Runs when the pump's status changes. `status` is the new status text, as the status text sensor shows it.
- **schedule_offset** (Optional, time, default `0min`): Shifts the pump's run time within each hour by up to 59 minutes, so two pumps do not start at the same moment.
- **schedules** (Optional, list): The schedules to select from. Each has:
  - **name** (Required, string): The option shown in the schedule select.
  - **windows** (Required, list): Each window has:
    - **start** (Required, `HH:MM`) and **end** (Required, `HH:MM`, up to `24:00`): The window. It cannot cross midnight; use two windows.
    - **minutes_per_hour** (Optional, 1 to 60, default `60`): How long the pump runs in each clock hour of the window.
    - **days_of_week** (Optional, default every day): For example `MON-FRI` or `SAT,SUN`.

  Windows of one schedule must not overlap on a day they share.

### Heater
- **id** (Required, ID), **output** (Required, ID): As for a pump.
- **requires** (Required, ID): The pump that moves water through the heater.
- **temperature_sensor** (Required, ID): The water temperature the thermostat acts on.
- **temperature_timeout** (Optional, time, default `2min`): A temperature sensor that has not published a usable reading for this long counts as lost, and the heater stops. A reading that is not a number is passed over and the last usable one stays in use until then, so one failed read does not stop the heater.
- **settle_time** (Optional, time, default `60s`): How long the pump must have been running before the temperature is trusted and the heater may fire.
- **cooldown_time** (Optional, time, default `10min`): How long the pump keeps running after the heater stops.
- **start_pump** (Optional, boolean, default `false`): Let the heater start its pump when it wants heat. Leave it off when the temperature is only right while the pump runs.
- **min_on_time** and **min_off_time** (Optional, time, default `3min`): Limits on how fast the heater may cycle.
- **heat_deadband** (Optional, temperature difference, default `0.5°F`): How far below the target the water must fall before heating starts.
- **heat_overrun** (Optional, temperature difference, default `0.5°F`): How far above the target heating continues.
- **interlocks** (Optional, list of binary sensor IDs): As on the hub, for this heater only.
- **return_temperature_sensor** (Optional, ID): The temperature of the water leaving the heater. The five options that follow need it. It uses `temperature_timeout` too: a return sensor that has not published for that long, or that reports no value, counts as lost.
- **max_return_temperature** (Optional, temperature, default `104°F`): Above this the heater stops with a fault.
- **ignition_timeout** (Optional, time, default `5min`): How long the heater may fire before the return water must be warmer than the inlet.
- **min_temperature_rise** (Optional, temperature difference, default `2°F`): How much warmer.
- **not_heating_action** (Optional, default `warn`): `warn` or `fault`: what to do when the return water is not that much warmer. With `warn` the heater keeps trying; with `fault` it stops until it is reset.
- **return_sensor_lost_action** (Optional, default `warn`): `warn` or `fault`: what to do when the heater fires while the return sensor is lost, so that neither check above can work. With `warn` the heater keeps heating; with `fault` it stops until it is reset. With `fault` the heater also does not start firing without a return reading: it waits with the status `Warning: sensor lost`, which latches nothing and ends when the reading arrives.
- **max_heating_time** (Optional, time, at least `1min`, default none): The longest the heater may fire without a break before it stops with a fault. It needs no return sensor.
- **feedback_sensor**, **feedback_timeout** and **on_state** (Optional): As for a pump.

### Entities
Every entity takes the usual entity options, including `device_id`.

| Platform | Needs | Entity | What it is |
|---|---|---|---|
| `switch` | `pump_id` | `pump` | Turns the pump on or off until its schedule next changes state. Shows the relay. |
| `switch` | | `service_mode` | Stops everything and blocks every start. |
| `select` | `pump_id` | `mode` | `Off`, `Auto` or `On`. |
| `select` | `pump_id` | `schedule` | The schedule `Auto` follows. |
| `binary_sensor` | `pump_id` | `running` | The pump is proven running. |
| `binary_sensor` | `pump_id` or `heater_id` | `problem` | A warning or fault is active. |
| `text_sensor` | `pump_id` or `heater_id` | `status` | The one reason the equipment is in its current state. |
| `button` | `pump_id` or `heater_id` | `reset_fault` | Clears a fault. |
| `button` | | `stop_all` | Opens every relay now and sets every pump and heater to off, which also resets their faults as switching them off one by one does. |
| `sensor` | `pump_id` | `runtime_today` | Hours the pump has run since midnight. It is not saved, so it also starts from zero after a restart. |
| `sensor` | `pump_id` | `circulating` | A list of sensors, see below. |
| `sensor` | | `estimated_free_chlorine` | A rough estimate of free chlorine from ORP and pH, see below. |
| `climate` | `heater_id` | | The heater's thermostat. `default_target_temperature` (default `80°F`) applies until a target is set. |

A **circulating** sensor republishes another sensor (`source_id`) only while the pump has been running for `settle_time` (default `60s`), and keeps its last value otherwise. If the source reports that it has no value (NaN) while the water circulates, the circulating sensor loses its value too, until the next reading. Use it for probes in the plumbing, such as pH, ORP and temperature, which read standing water when the pump is off. It takes its unit, icon, device class and decimals from the source.

### Estimated free chlorine
`estimated_free_chlorine` is a sensor that works out roughly how much free chlorine (in ppm) the ORP and pH readings stand for. **It is an estimate, and a rough one.** It depends on the stabilizer level you enter, it has to be calibrated against test kit readings, and before that it can be wrong several times over. It does not replace testing the water. Nothing in this component uses it to control anything, and it should not be used that way in an automation either.

- **orp_sensor** (Required, ID): The ORP sensor, in mV.
- **ph_sensor** (Required, ID): The pH sensor.
- **temperature_sensor** (Optional, ID): The water temperature, in °C. Without it the water is taken to be at 25 °C. It is a small correction.
- **cyanuric_acid** (Optional, ppm, default `0ppm`): The stabilizer (cyanuric acid) level from a test kit, up to `300ppm`. It cannot be measured by the device, and the estimate is nearly proportional to it, so enter it and keep it up to date.
- **reference_orp** (Optional, mV, default `700mV`): The ORP this probe reads in water with 0.1 ppm of hypochlorous acid. This is the calibration, see below.
- **slope** (Optional, mV, default `80mV`): How much the ORP rises for every tenfold increase of hypochlorous acid.
- The usual sensor options. The unit is ppm.

Point `orp_sensor`, `ph_sensor` and `temperature_sensor` at circulating sensors when the probes sit in the plumbing. The estimate is worked out again whenever one of its sensors publishes, so it then holds its value while the pump is off, as they do. It has no value until both ORP and pH have one, and it loses its value (Home Assistant shows "unknown") while a reading is NaN or outside what the model covers: ORP 0 to 1000 mV, pH 6 to 9, water 0 to 45 °C. It stops at 20 ppm; a reading of 20 means "off the scale". A probe that just stops publishing is not noticed: the estimate, like a circulating sensor, keeps its last value. To catch that, give the probe's own sensor a `timeout` filter, which makes it report that it has no value.

**How it works.** An ORP probe responds to hypochlorous acid (HOCl), the form of chlorine that does the work, and not to the rest of what a test kit counts as free chlorine. The estimate takes three steps:

1. *ORP to HOCl.* The ORP is taken to rise by `slope` for every tenfold increase of HOCl, and to be `reference_orp` at 0.1 ppm. There are no dependable published figures for this step. In theory the slope is about 30 mV; real probes in pool water are reported to respond several times more steeply, each make differently, and two probes in the same water can read tens of mV apart. The defaults are round, nominal figures, which is why the estimate needs calibrating.
2. *HOCl to unbound chlorine.* The share of unbound chlorine that is HOCl follows from the pH and the pKa of HOCl (7.54 at 25 °C), which changes with temperature as measured by Morris (J. Phys. Chem. 70, 1966).
3. *HOCl to chlorine bound to stabilizer.* Cyanuric acid holds most of the free chlorine in reserve: with 30 ppm of it at pH 7.5, about 97% is bound. The amount is worked out from the three equilibria that dominate at pool pH, with the constants of O'Brien, Morris and Butler (1974) as quoted by Falk et al. (Water 11, 2019, 1314). This is an approximation of their full model: it leaves out the other chlorinated species, which matter below pool pH and when there is more chlorine than stabilizer, and it uses the 25 °C constants at every temperature.

The model and its sources are set out in full in `sensor/chlorine_core.cpp`.

**What limits it.**
- Small ORP errors are large chlorine errors: with the default slope, 24 mV doubles or halves the estimate. Probes drift as they age and foul, so the calibration does not last.
- ORP responds to anything that oxidizes or reduces, not just chlorine: non-chlorine shock, bromine, and the hydrogen from a salt cell near the probe can all move it.
- The stabilizer level is whatever was last entered. It falls with backwashing and rain and rises with stabilized chlorine.
- The estimate is of free chlorine. It says nothing about combined chlorine.

**Calibrating.**
1. Measure cyanuric acid with a test kit and enter it as `cyanuric_acid`.
2. With the pump running and the readings steady, measure free chlorine with a test kit and note the estimate at the same moment.
3. Add `slope × log10(estimate ÷ test kit reading)` to `reference_orp`. For example, when the estimate is 6.0 and the kit reads 3.0, with the defaults: 700 + 80 × log10(2) = 724 mV.
4. Leave `slope` alone unless the estimate is right at one chlorine level and wrong at another. To set it, take the ORP and a test kit reading at two chlorine levels at least three times apart, with the same pH and stabilizer: the slope is `(higher ORP − lower ORP) ÷ log10(higher reading ÷ lower reading)`. Then repeat step 3.

### Actions and conditions
```yaml
- pool_control.pump.set_mode:
    id: main_pump
    mode: AUTO          # OFF, AUTO or ON
- pool_control.pump.run_for:
    id: cleaner_pump
    duration: 2h        # run for this long, whatever the schedule says
- pool_control.pump.reset_fault: main_pump
- pool_control.heater.reset_fault: heater
- pool_control.stop_all:

- if:
    condition:
      pool_control.pump.is_running: main_pump
- if:
    condition:
      pool_control.pump.has_fault: main_pump
- if:
    condition:
      pool_control.heater.has_fault: heater
```

`run_for` works on a pump in Auto mode. The duration counts from when the relay turns on, so waiting for the upstream pump's lead time or for the minimum off-time does not shorten the run. A run that cannot start within its own duration, for example because the upstream pump is off, is dropped. Once started, the time keeps counting if a fault, an interlock or service mode stops the pump.

The reasons passed to `on_fault` and `on_warning` are `no_flow`, `no_current`, `sensor_lost`, `unexpected_flow`, `unexpected_current`, `no_temperature`, `high_return_temperature`, `max_heating_time`, `not_heating` and `relay_mismatch`.

## Tests
The control logic is in `pool_core.cpp` and the chlorine estimate's chemistry in `sensor/chlorine_core.cpp`. Neither includes an ESPHome header, so they are tested on a desktop with GoogleTest. The configuration schema and the generated C++ are tested with pytest against ESPHome itself.

The rest of the component (its entities, triggers, actions and conditions, the relay writes, what is saved across a restart) is tested as running firmware: `tests/integration/pool_control.yaml` is built for the host platform with a simulated pool around it, started as a program, and driven over the native API as Home Assistant would. The estimated free chlorine sensor is part of that firmware, fed by simulated ORP and pH probes. A second firmware, `pool_control_no_heater.yaml`, has one pump and nothing optional, which proves that the component builds and runs with the heater, the sensors and the clock left out.

```
python scripts/run_unit_tests.py        # C++ logic tests; add --zig on a machine with no compiler
pytest tests/components/pool_control    # config and code generation tests; needs `pip install esphome pytest`
python scripts/run_host_tests.py        # the running firmware; on Windows this runs in WSL, see the script
```
