# `pool_control` design and requirements

Status: **draft for review**. Nothing described here is built yet. No device config or component code is written until this document is agreed.

This document covers two things:

1. The new `pool-controller` device (hardware, sub-devices, entity layout).
2. The requirements for a new `pool_control` component that replaces `pool_controller`.

Requirements carry an ID (`P-3`, `H-7`, ...) so they can be discussed, changed or dropped individually. Each is marked **Must** (first release), **Should** (wanted, can follow shortly after) or **Later** (designed for, not built yet). Open decisions are collected in [section 12](#12-decisions-and-open-questions).

---

## 1. Goals and non-goals

### Goals

- **Stable first.** The controller runs the pool correctly for weeks unattended, through restarts, WiFi loss and Home Assistant outages.
- **Safe by default.** Every failure this component can detect ends with equipment off, not on. A heater never fires without confirmed circulation.
- **Flexible.** The same component serves a pool with one pump and nothing else, and a pool with several pumps, flow switches, power metering and a heater. Every sensor is optional, and missing sensors degrade features rather than block them.
- **Explainable.** At any moment the controller can say why each piece of equipment is on or off. The previous attempt was hard to debug because that answer lived only in logs.
- **Core quality.** Code and config follow upstream ESPHome conventions closely enough that the component could be submitted upstream.

### Non-goals for the first release

- Touchscreen UI and the UART link to the display (see [section 10](#10-future-display-link) for what the design reserves for it).
- Chemical dosing. pH and ORP are monitored only.
- Variable-speed pump control. The pump model leaves room for it.
- Fill and drain automation, valve actuators, salt chlorinator control, lights.
- Learned current-baseline anomaly detection (see [section 8](#8-what-changes-from-pool_controller)).

---

## 2. Hardware

### 2.1 Controller board

The board is the **Waveshare ESP32-S3-ETH-8DI-8RO**. The flow switches use its digital inputs **DI7 and DI8**.

| Function | Board resource | ESPHome |
|---|---|---|
| Relays 1 to 8 | TCA9554 I/O expander, I2C address `0x20`, pins 0 to 7 | `pca9554` + `output: gpio` |
| Digital inputs DI1 to DI8 | GPIO4 to GPIO11, isolated | `binary_sensor: gpio`, `INPUT_PULLUP`, inverted |
| I2C bus | SDA GPIO42, SCL GPIO41 (shared with RTC and relay expander) | `i2c` |
| RS485 (isolated) | TX GPIO17, RX GPIO18 | `uart` + `modbus` |
| RTC | PCF85063 on the I2C bus | `time: pcf85063` |
| Ethernet | W5500 on GPIO12 to GPIO16 | unused for now |
| Buzzer / RGB LED | GPIO46 / GPIO38 | optional fault indication |

Relay contacts are rated 10 A at 250 V AC.

### 2.2 Wiring plan

| Signal | Connection |
|---|---|
| Main pump | Relay 1 |
| Cleaner (auxiliary) pump | Relay 2 |
| Heater | Relay 8 |
| Main pump flow switch | DI7 (GPIO10) |
| Cleaner pump flow switch | DI8 (GPIO11) |
| PZEM-6L24 power meter | RS485 (GPIO17/18) |
| EZO pH, ORP, 2 × RTD on the i4 board | Second I2C bus on the pin header: SDA GPIO1, SCL GPIO2 |
| Reserved for the future display link | Header UART pins GPIO43/44 |

Removed: PCF8574 expansion board. Parked: the 7" touch display.

### 2.3 Hardware points to verify

These are hardware matters, not firmware, but each can make the firmware look flaky:

- **HW-1: Pump load on the relays.** Resolved: the board relays switch contactor coils only, so the 10 A contact rating is not a concern.
- **HW-2: Separate I2C bus for the EZO board.** Decided: the EZO board gets its own bus on header pins GPIO1 and GPIO2, leaving the relay expander and RTC alone on the onboard bus. A sensor cable fault then cannot disturb relay control. The new bus needs pull-ups to 3.3 V (about 4.7 kΩ) unless the EZO carrier board has them.
- **HW-3: Header pins.** The header exposes GPIO0, 1, 2, 3, 19, 20, 21, 41, 42, 43, 44, 45, 47 and 48. GPIO0, 3 and 45 are strapping pins and 19/20 are USB, so after the sensor bus the pins that remain freely usable are 21, 43, 44, 47 and 48.
- **HW-4: RTC battery.** With the RTC backed up, schedules keep working after a power cut with no network. Worth fitting.
- **HW-5: Ethernet.** The board has it. If a cable to the pad is ever practical, it removes WiFi as a source of instability. Not required by this design.

---

## 3. Device and sub-device layout

Device name: `pool-controller`. Sub-devices are declared in the device YAML under `esphome: devices:`. The component does not create devices; every entity it creates accepts the standard `device_id`.

| Entity | Type | Sub-device | Category |
|---|---|---|---|
| **Pool Pump** | | | |
| Pump | switch | Pool Pump | |
| Mode | select | Pool Pump | config |
| Schedule | select | Pool Pump | config |
| Status | text sensor | Pool Pump | diagnostic |
| Problem | binary sensor | Pool Pump | diagnostic |
| Running | binary sensor | Pool Pump | |
| Flow | binary sensor | Pool Pump | diagnostic |
| Runtime Today | sensor | Pool Pump | diagnostic |
| Reset Fault | button | Pool Pump | config |
| Power, Energy | sensor (PZEM) | Pool Pump | |
| Current, Voltage, Power Factor | sensor (PZEM) | Pool Pump | diagnostic |
| **Pool Cleaner** | | | |
| Same set as Pool Pump | | Pool Cleaner | |
| **Pool** | | | |
| Temperature | sensor | Pool | |
| pH | sensor | Pool | |
| ORP | sensor | Pool | |
| **Pool Heater** | | | |
| Heater (shows pool temperature) | climate | Pool Heater | |
| Return Temperature | sensor | Pool Heater | diagnostic |
| Status | text sensor | Pool Heater | diagnostic |
| Problem | binary sensor | Pool Heater | diagnostic |
| Reset Fault | button | Pool Heater | config |
| **Pool Controller** (main device) | | | |
| Service Mode | switch | main | config |
| Supply Voltage | sensor (PZEM) | main | diagnostic |
| Controller Temperature, WiFi, uptime, restart, ... | from base packages | main | diagnostic |

This placement is agreed.

---

## 4. Component architecture

### 4.1 Shape

`pool_control` is a hub component with entity platforms, the layout used throughout core and the one `bed_sensor` was moved to in #108:

```
components/pool_control/
  __init__.py        hub schema: pumps, heaters, interlocks, schedules
  switch.py          pump switch, service mode
  select.py          pump mode, schedule
  climate.py         heater
  sensor.py          runtime, circulation-gated sensor
  binary_sensor.py   problem, running
  text_sensor.py     status
  button.py          reset fault
  *.h / *.cpp
```

The hub owns all control logic. Entities are thin: they forward commands to the hub and publish what the hub reports. A config with no entities at all is valid and still runs the schedules.

### 4.2 Equipment model

The old component had exactly one `primary_pump`, a list of `auxiliary_pumps`, and one heater. The new model is a list of equipment with declared dependencies:

- **Pump**: a relay output plus optional sensors. Zero or more.
- **Heater**: a relay output, a temperature sensor and a setpoint. Zero or more.
- Each pump or heater may name one pump it **requires**, its upstream pump. A cleaner booster requires the main pump. A heater requires the pump that circulates water through it. A waterfall pump on its own plumbing requires nothing.
- A pump's `requires` link carries two times. **Lead time**: how long the upstream pump must have been running before the downstream pump may start. **Run-on time**: how long the upstream pump is kept on after the downstream pump stops. Both default to 5 s.
- A heater has the same two waits under names that say what they are for. **Settle time**: how long the pump must have been running before the temperature reading is trusted and the heater may fire, default 60 s. **Cooldown time**: how long the pump is kept on after the heater stops, default 10 min.
- Spare relays may later drive other things (fill valve, dosing pump). Those would be a third equipment type using the same `requires` link, so nothing in the model needs to change for them.

This covers one pump, two independent pumps, a main pump with any number of dependents, and a heater on any of them, with no "primary" special case in the code.

### 4.3 Demand and inhibit

This is the centre of the design and the main change from the old component, where the schedule tick, the switch and the sequencing logic each turned pumps on and off directly and had to be kept from fighting.

Each piece of equipment has:

- A set of **demands**, reasons it should run: its schedule, a manual on, a downstream device that is running or still inside its run-on or cooldown time.
- A set of **inhibits**, reasons it must not run: mode is Off, service mode, an interlock input, a latched fault, minimum off-time, its upstream pump has not yet been running for the lead or settle time, boot hold-off.

Once per tick the hub evaluates, for each piece of equipment in dependency order:

```
should_run = any(demand) and not any(inhibit)
```

A single state machine per piece of equipment then moves the relay toward `should_run`, respecting sequencing and timers. Nothing else writes a relay. The winning demand or inhibit is published as the status text, which is how the controller explains itself.

### 4.4 Pump state machine

```
OFF -> STARTING -> RUNNING -> STOPPING -> OFF
          |           |
          +--> FAULT <-+        (retry after delay, or latch)
```

- `STARTING`: relay on, waiting for the running proof within the prime timeout. With no flow or current sensor the relay state is the proof and this state is passed through at once.
- `RUNNING`: the pump's **running** state is true. Downstream devices may start once it has held for their lead or settle time.
- Missing running proof (never arrives, or is lost) is handled according to `not_running_action`. With `warn`, the default, the relay stays on, the pump shows a warning, and it simply counts as not running: downstream devices stop and wait. With `fault`, the pump moves to `FAULT`.
- `STOPPING`: downstream devices are stopped first, their run-on or cooldown times are served, then this pump's relay opens.
- One case is always a fault, whatever `not_running_action` says: a pump with both sensors that draws current but has no flow. The motor is turning and no water is moving, which is dry running or a blockage, not a disconnect switched off.
- `FAULT`: relay off. Retries automatically a limited number of times, then latches until reset.

#### Running state

Every pump tracks one boolean, **running**, taken from the best evidence configured:

1. `flow_sensor`, if configured: running while the relay is on and flow is present.
2. Otherwise `current_sensor`, if configured: running while the relay is on and current is above `current_on_threshold`.
3. Otherwise: running while the relay is on.

Everything that asks "is the pump running" uses this one value: lead times, the heater interlock, temperature settle time, runtime statistics and the `Running` entity. A pump with both sensors uses flow for running; its current sensor then tells a dry-running motor from a switched-off one (P-8a) and feeds the warnings in P-11.

### 4.5 Heater state machine

```
OFF -> WAITING -> HEATING -> COOLDOWN -> IDLE
```

- `WAITING`: heat is wanted but the pump is not running or has not been running for the settle time. By default the heater does not start the pump itself.
- `COOLDOWN`: heater relay is off and the heater holds a demand on its pump until the cooldown time has elapsed.

---

## 5. Functional requirements

### 5.1 Pumps

| ID | Priority | Requirement |
|---|---|---|
| P-1 | Must | Any number of pumps, including zero. Each has a relay `output` and a name. |
| P-2 | Must | A pump may declare one upstream pump it `requires`, with a `lead_time` (default 5 s) and a `run_on_time` (default 5 s). It starts only after the upstream pump has been running continuously for the lead time. Cycles are rejected at config validation. |
| P-3 | Must | A demand on a pump is also a demand on its upstream pump, and remains one for `run_on_time` after the downstream pump stops. Scheduling the cleaner brings the main pump up without a matching main-pump schedule. When the upstream pump is asked to stop, downstream devices stop first and their run-on or cooldown times are served before its relay opens. Faults, interlocks, service mode and `stop_all` do not wait. |
| P-4 | Must | Each pump has a **mode**: `Off`, `Auto`, `On`. `Off` is an inhibit. `Auto` follows the schedule and other demands. `On` is a permanent manual demand. Mode is restored after restart. |
| P-5 | Must | The pump **switch** entity shows whether the pump is actually running. Turning it on or off sets a manual override that lasts until the next schedule transition, then `Auto` resumes. It never changes the mode. |
| P-6 | Must | Configurable minimum off-time, default 60 s, and minimum on-time, default 0, to protect the motor from rapid cycling. Safety stops ignore minimum on-time. |
| P-7 | Must | Each pump tracks a **running** state from the best evidence configured: `flow_sensor` (binary sensor), else `current_sensor` above `current_on_threshold` (default 0.5 A), else the relay state. Both sensors are optional. Exposed as a binary sensor. |
| P-8 | Must | With a flow or current sensor as the running proof, the pump is **not running** if proof has not arrived within `prime_timeout` (default 30 s) after the relay closes, or has been lost for longer than `loss_timeout` (default 5 s). The response is set by `not_running_action`, default `warn`. `warn`: the relay stays on, a `no flow` or `no current` warning is shown, and downstream devices stop until the pump is running again. This is the case of the manual disconnect being switched off to add chlorine. `fault`: the pump is stopped and a fault is raised. |
| P-8a | Must | With **both** a flow sensor and a current sensor: current above `current_on_threshold` with no flow, past `prime_timeout` after start or for longer than `loss_timeout` while running, always stops the pump with a `no flow` fault. `not_running_action` does not apply to this case; it governs only the case where there is neither flow nor current. If the current sensor has stopped publishing, its reading is unknown and `not_running_action` applies. |
| P-9 | Must | A fault from P-8a, or from P-8 with `not_running_action: fault`, retries after `retry_delay` (default 5 min) up to `max_retries` (default 2). After that it latches until the reset button, the reset action, or a mode change to `Off`. |
| P-10 | Must | With neither sensor the pump is running as soon as its relay closes, so P-8 never applies. The lead or settle time of each downstream device provides the start-up margin. |
| P-11 | Should | Warnings from a current or power sensor that is not the running proof: commanded on but drawing nothing, and drawing power while commanded off (welded contactor). Neither stops the pump. |
| P-12 | Must | A current sensor used as the running proof that stops publishing for `sensor_timeout` (default 30 s) is treated as unknown, not as its last value. The pump counts as not running and `not_running_action` applies, with the reason shown as `sensor lost`. For a sensor used only for warnings, the warnings are suspended instead. |
| P-13 | Should | Flow detected while the pump has been off for more than 30 s raises a warning (stuck flow switch or equipment running outside the controller). |
| P-14 | Should | `Runtime Today` sensor per pump, reset at local midnight. Measured from proven running time. |
| P-15 | Should | Timed manual run: an action `pool_control.pump.run_for` with a duration, for "run the cleaner for 30 minutes" without touching schedules. |
| P-16 | Later | Variable-speed pumps: a pump type whose demands carry a speed and the highest wins. |

### 5.2 Schedules

| ID | Priority | Requirement |
|---|---|---|
| SC-1 | Must | Each pump has zero or more named schedules defined in YAML. A select entity chooses the active one. A pump with exactly one schedule needs no select. |
| SC-2 | Must | A schedule is a list of windows: `start`, `end`, optional `days_of_week`, optional `minutes_per_hour` (default 60). Start and end have one-minute resolution. `24:00` is allowed as an end. |
| SC-3 | Must | `minutes_per_hour` below 60 runs the pump for the first N minutes of each clock hour inside the window. The schedule is a pure function of the wall clock, with no runtime accounting. See [section 8](#8-what-changes-from-pool_controller) for why. |
| SC-4 | Must | Overlapping windows inside one schedule are rejected at validation. |
| SC-5 | Must | While the clock is invalid, schedules produce no demand. Modes `On`, manual override and safety logic all still work. The status text says the clock is not set. |
| SC-6 | Must | A time source is required only when at least one schedule is configured. |
| SC-7 | Must | Clock jumps (NTP correction, DST) cause at most one normal schedule transition. They never cause rapid cycling, because minimum off-time still applies. |
| SC-8 | Should | Optional per-pump `offset` in minutes for the duty cycle so two controllers, or a pump and a heat pump, do not all start on the hour. |
| SC-9 | Later | Schedule windows editable at runtime from Home Assistant or the display. |

### 5.3 Heater

| ID | Priority | Requirement |
|---|---|---|
| H-1 | Must | A heater is a `climate` entity with modes `OFF` and `HEAT`, reporting action `OFF`, `IDLE` or `HEATING`. Mode and target are restored after restart. |
| H-2 | Must | A heater `requires` a pump. The heater relay closes only while that pump is running and has been for `settle_time`. It opens the moment the pump stops running, whatever the reason. Config validation rejects a heater with no pump. |
| H-3 | Must | On-off control with hysteresis: heat on at `target - heat_deadband`, off at `target + heat_overrun`. Defaults 0.5 °F each. |
| H-4 | Must | `settle_time` (default 60 s): how long the pump must have been running before the temperature reading is trusted and the heater may fire. Water sitting in the pipe is not pool temperature. While the pump is not running the climate entity keeps showing the last trusted reading. |
| H-5 | Must | A missing, `NaN` or stale temperature reading stops heating. |
| H-6 | Must | `cooldown_time` (default 10 min, the figure recommended for this heater): whenever the heater relay opens after heating, the heater holds a demand on its pump for this long. A user turning the pump to `Off` during cooldown is deferred until it ends; faults, service mode and interlocks are not deferred. |
| H-7 | Must | Minimum heater on-time and off-time (defaults 3 min each) to prevent short cycling. Safety stops ignore them. |
| H-8 | Must | Configurable setpoint limits and step. Defaults 60 to 90 °F, step 1 °F. Internal units are °C as in all of ESPHome; the source sensor must report °C. |
| H-9 | Must | `start_pump` option, default `false`. When `false` the heater only heats while something else is running the pump, and its only demand on the pump is cooldown. When `true`, for setups whose temperature sensor reads correctly without circulation, the temperature is trusted at all times and a heater in `HEAT` mode below target demands its pump. `settle_time` then still delays firing after the pump is running. |
| H-10 | Must | Heaters do not use `lead_time` or `run_on_time`. `settle_time` and `cooldown_time` take their place. |
| H-11 | Should | Optional `return_temperature_sensor`. Heater is shut off with a fault if return temperature exceeds `max_return_temperature`. |
| H-12 | Should | With a return sensor: if the heater has been commanded on for `ignition_timeout` (default 5 min) and return temperature is not above inlet temperature by a minimum rise, raise a "not heating" warning (out of gas, heater's own lockout, pressure switch open). |
| H-13 | Should | Optional maximum continuous heating time, after which the heater stops with a latched fault. Default off. |
| H-14 | Later | Heat pumps with cooling, solar heating with a roof sensor and valve, multiple heat sources with priority. |

### 5.4 Pool sensors

| ID | Priority | Requirement |
|---|---|---|
| W-1 | Must | pH, ORP and temperature probes are plain ESPHome sensors configured in the device YAML. The component does not own them. |
| W-2 | Should | A `pool_control` sensor platform that mirrors a source sensor only while a named pump has been `RUNNING` for a settle time, and otherwise holds its last value. Inline probes read stagnant pipe water when the pump is off. This gives Home Assistant a clean Pool Temperature, pH and ORP history without template sensors. The heater uses the same logic internally (H-4). |
| W-3 | Later | Dosing outputs, with their own interlocks and daily limits. |
| W-4 | Should | An estimated free chlorine sensor derived from ORP and pH, with temperature as a minor correction. ORP tracks only the active form of chlorine, so the estimate depends on the stabilizer (cyanuric acid) level, which cannot be measured here. It therefore takes a configurable stabilizer level and a calibration set from test kit readings (the probe's reference ORP and slope, see "As implemented"), is named as an estimate, and is never used as a control input. Uses the circulation-gated readings from W-2. |

---

## 6. Safety and reliability requirements

### 6.1 Interlocks and service

| ID | Priority | Requirement |
|---|---|---|
| S-1 | Must | Optional list of `interlocks` (binary sensors), global or per equipment. An active interlock is an inhibit: affected equipment stops in dependency order and cannot start. Replaces `disable_pumps_sensor`. |
| S-2 | Must | A **Service Mode** switch that inhibits everything. Persisted across restarts so a power blip during filter cleaning does not start a pump. |
| S-3 | Must | An action `pool_control.stop_all` that opens every relay immediately, heaters first, with no sequencing delays. |
| S-4 | Later | Optional freeze protection: an air or water temperature sensor and a threshold. Below it, selected pumps receive a demand. It does not override service mode or faults. Not needed on this pool, which is winterized. |

### 6.2 Fail-safe behaviour

| ID | Priority | Requirement |
|---|---|---|
| S-5 | Must | At boot all relays are driven off before anything else, and stay off for a `boot_delay` (default 30 s). This also serves as the minimum off-time after an unknown outage, with no persisted timestamps. |
| S-6 | Must | A relay write that fails (for example the I/O expander not answering) is detected where the output type allows it, logged, and raised as a controller problem. The hub re-asserts every relay state periodically so a glitched expander converges back to the intended state. |
| S-7 | Must | On an orderly shutdown (OTA, restart button, safe mode) heaters are switched off first, then pumps in dependency order. Cooldown is skipped and this is logged. |
| S-8 | Must | The controller never depends on Home Assistant, the API connection or WiFi to run. The device YAML sets `reboot_timeout: 0s` for API and WiFi so a network outage does not restart the pool. |
| S-9 | Must | Losing the future display link has no effect on control. |
| S-10 | Must | No flash writes in steady state. Only user-initiated changes (mode, schedule selection, climate target, service mode) are persisted. |
| S-11 | Must | The control loop never blocks. No `delay()`, no waiting on a sensor. |
| S-12 | Must | All interval arithmetic is correct across `millis()` rollover. |

### 6.3 Faults and status

| ID | Priority | Requirement |
|---|---|---|
| F-1 | Must | Every pump and heater has one **status** value from a fixed list, for example `Off`, `Off (schedule)`, `Waiting for Pool Pump`, `Starting`, `Running (schedule)`, `Running (manual)`, `Running (heater cooldown)`, `Minimum off time`, `Service mode`, `Interlock`, `Fault: no flow`. Exposed as a text sensor. |
| F-2 | Must | Every pump and heater has one **problem** binary sensor that is on for any fault or warning. Finer detail is in the status text. This replaces the six separate problem sensors per pump of the old component. |
| F-3 | Must | Faults stop equipment. Warnings do not. Which is which is fixed per condition and documented. |
| F-4 | Must | Latched faults clear by reset button, reset action, or setting the mode to `Off`. They do not clear on restart: the fault is persisted. |
| F-5 | Must | Automation triggers `on_fault` and `on_warning` on the hub, carrying the equipment and reason, so the device YAML can sound the buzzer or Home Assistant can notify. |
| F-6 | Must | Every state transition is logged once at `INFO` with its reason. Nothing logs on every loop. |
| F-7 | Should | A fault on one pump stops only that pump and what requires it. Unrelated equipment keeps running. |

---

## 7. Configuration surface

A sketch, to make the requirements concrete. Names will be settled during implementation.

Minimal pool, one pump on a timer:

```yaml
pool_control:
  pumps:
    - id: pump
      output: pump_relay
      schedules:
        - name: Normal
          windows:
            - start: "8:00"
              end: "20:00"

switch:
  - platform: pool_control
    pump_id: pump
    name: "Pool Pump"
```

This pool:

```yaml
pool_control:
  id: pool
  pumps:
    - id: main_pump
      output: main_pump_relay
      flow_sensor: main_flow
      current_sensor: main_pump_current
      not_running_action: warn
      schedules:
        - name: Normal
          windows:
            - start: "4:00"
              end: "6:00"
            - start: "6:00"
              end: "18:00"
              minutes_per_hour: 40
              days_of_week: MON-FRI
        - name: Always Except Peak
          windows: [...]
    - id: cleaner_pump
      output: cleaner_pump_relay
      requires:
        pump: main_pump
        lead_time: 5s
        run_on_time: 5s
      flow_sensor: cleaner_flow
      current_sensor: cleaner_pump_current
      schedules:
        - name: Normal
          windows:
            - start: "4:00"
              end: "5:00"
  heaters:
    - id: heater
      output: heater_relay
      requires: main_pump
      temperature_sensor: water_temp
      return_temperature_sensor: return_temp
      settle_time: 60s
      cooldown_time: 10min
      start_pump: false

climate:
  - platform: pool_control
    heater_id: heater
    name: None
    device_id: heater_device

select:
  - platform: pool_control
    pump_id: main_pump
    device_id: main_pump_device
    mode:
      name: "Mode"
    schedule:
      name: "Schedule"
```

For a pump, `requires: main_pump` is accepted as a short form that takes the default times.

Actions: `pool_control.pump.set_mode`, `pool_control.pump.run_for`, `pool_control.reset_fault`, `pool_control.stop_all`. Conditions: `pool_control.pump.is_running`, `pool_control.has_fault`. Triggers: `on_fault`, `on_warning`, `on_state` per equipment.

**As implemented.** The sketch above was written before the code. The settled names and every option are in the component's [README](../../components/pool_control/README.md); where the two differ, the README is right. The differences:

- Entities are keyed under their platform entry (`switch: - platform: pool_control`, `pump_id: ...`, `pump: {name: ...}`), the way ESPHome hubs expose several entities, not one entity per entry.
- The fault actions and conditions are per pump or heater: `pool_control.pump.reset_fault`, `pool_control.pump.has_fault`, `pool_control.heater.reset_fault` and `pool_control.heater.has_fault`.
- There is a `stop_all` button as well as the action.
- A heater fault (H-11, H-13) is never retried: it latches at once, survives a restart, and is cleared by a reset or by switching the heater off. The "not heating" check (H-12) takes its minimum rise from `min_temperature_rise`, and `not_heating_action: fault` turns its warning into such a fault. A return sensor that is lost while the heater fires leaves H-11 and H-12 blind; it is a warning too, and `return_sensor_lost_action: fault` turns it into such a fault.
- A reset (F-4), by button, action, `Off` mode or heat mode off, does nothing while the cause of the fault can still be seen with the equipment off: a pump's current sensor that is still lost, a heater's return sensor that is still lost, or return water still above the limit. Switching on would only fault again. A pump's retry (P-9) waits in the same way, and a heater with `return_sensor_lost_action: fault` does not start firing without a return reading; it waits with a warning and latches nothing.
- `on_state` passes the new status text as `status`.
- P-5: the pump switch shows the relay, that is what the controller is asking of the pump, and not the running proof. The two differ while a pump is switched on but not proven running (`not_running_action: warn` with the disconnect off); the `Running` and `Problem` entities show that case. A switch that read off while its relay was on could not be used to turn the pump off.
- P-11: both halves are warnings that leave the pump alone. Current while off is `unexpected_current`; flow without current while on is `no_current`, raised after `prime_timeout` from the start and `loss_timeout` without current. Flow while off and current while off each have their own timeout (`unexpected_flow_timeout`, `unexpected_current_timeout`), because water coasts on after the motor stops and current does not.
- A circulating sensor passes on a source that reports no value (NaN) while the water circulates, so a failed probe shows as unavailable and not as its last reading. While the pump is off it keeps its value whatever the source says. A source that only stops publishing is for a `timeout` filter on that source to catch.
- Saved state is checked by the core when it is restored: a fault reason or state that a pump or heater cannot have is passed over, and more saved retries than are allowed count as all used.
- S-3: `stop_all` also sets every pump to `Off` and every heater's heat mode off, so that nothing starts again on its own. Like those changes made one by one (F-4), it resets faults whose cause is gone.
- C-4 and C-10: the component is built for ESP32 (the `pool-controller` device, with ESP-IDF) and for the host platform, as a full firmware and as one with a single pump and nothing optional. It uses no platform-specific calls, but it is not built for ESP8266, RP2040 or ESP32 with Arduino, because no device here needs it. The configuration tests cover a minimal and a full configuration without compiling them.
- W-4 is built, as the `estimated_free_chlorine` sensor. Its calibration is not an offset in ppm but the probe's `reference_orp` and `slope` in mV: a probe that reads a few mV off is wrong by a factor in ppm, not by a fixed amount. It needs no pump, because it reads the circulation-gated sensors of W-2. The model and its limits are in the README.
- S-6: no ESPHome output reports a failed write, so the failure is detected one step later, by an optional `feedback_sensor` per pump and heater that shows what the relay is really doing. A disagreement that lasts for `feedback_timeout` is a warning. The periodic re-assertion of every relay is as designed.

---

## 8. What changes from `pool_controller`

| Old behaviour | New behaviour | Reason |
|---|---|---|
| One `primary_pump`, list of `auxiliary_pumps`, with separate C++ classes | Flat `pumps` list with `requires` | Handles zero, one or many pumps and independent pumps. Removes the special-case code paths. |
| Schedule tick, switch and sequencing each wrote relays | One demand/inhibit evaluation, one state machine per equipment | Removes the fights between code paths. Makes "why is it on" answerable. |
| Schedule select with built-in `Off` and `Always` entries, plus a switch whose manual state the schedule could undo a second later | Separate `Mode` (Off/Auto/On) and `Schedule` selects, switch as a defined temporary override | The interaction between the switch and the schedule was undefined. |
| Fractional runtime tracked by accumulating measured run seconds per hour slot, snapshotted to flash every 5 minutes and on every start and stop, with resume rules after restart | Duty cycle derived from the clock: first N minutes of each hour | Removes runtime accounting, restart recovery, slot-boundary catch-up and about 300 flash writes a day. A restart needs no recovery because there is no state to recover. Cost: a pump that lost 10 minutes to a fault does not make them up later in the hour. |
| Runtime measured from flow, falling back to current, falling back to command; motor start measured separately from current | One **running** state with the same fallback order, used for sequencing, the heater interlock and statistics | One answer to "is it running" instead of two that could disagree. |
| One global `sequence_delay` of 2 s in both directions | `lead_time` and `run_on_time` per downstream pump, `settle_time` and `cooldown_time` per heater | A heater and a cleaner need very different times. |
| Learned current baseline: EMA, drift EMA, variance, inrush capture, five anomaly types, persisted baseline, reset button, enable switch | Fixed thresholds for "on but no power" and "off but drawing power" | About a third of the old code, and the hardest part to verify. It can return later as a separate optional component that observes a pump, without being in the control path. |
| Heater was a `water_heater` entity with mode `GAS` | `climate` entity with `HEAT` | As requested. Climate gives proper Home Assistant thermostat cards and an action state. |
| Heater turned off 2 s before the pump | Configurable cooldown time, default 10 min | Most heater manufacturers require post-circulation to carry residual heat out of the exchanger. |
| Temperature trusted 15 s after pump start, sensor unit detected at runtime | Configurable settle time, default 60 s; sensor must be °C | Removes a unit-sniffing special case. |
| Flow loss only stopped the pump when a current sensor also confirmed the motor | `not_running_action` per pump: `warn` (default) or `fault` | The manual disconnect is switched off on purpose to add chlorine and must not fault the pump. Either way the heater and downstream pumps stop the moment the pump is not running. A pump with both sensors is still always stopped when it draws current without flow (P-8a), so on such a pump `warn` costs nothing. With a flow sensor alone, a pump that has really lost prime keeps its relay on until someone acts on the warning. |
| Six problem sensors, a text sensor, a switch and a button per pump | One status, one problem sensor, one reset button | Fewer entities, same information. |
| Entities declared inside the hub schema | Entity platforms | Core convention. Users create only the entities they want, each with `device_id`. |

The firmware trouble that was observed centred on the power-based fault detection, which is the learned-baseline row above. There was at least one other problem that is no longer remembered, so the rest of this table reflects where the old design carried the most complexity and the least defined behaviour, not a diagnosis. Because power sensing caused the trouble, current is used in only two plain ways: as a fixed-threshold running proof when there is no flow sensor (P-7), which by default only warns (P-8), as the second witness that turns "no flow" into a dry-run fault (P-8a), and for warnings that never stop a pump (P-11). Nothing is learned and nothing is persisted.

---

## 9. Code and quality requirements

| ID | Requirement |
|---|---|
| C-1 | Namespace `esphome::pool_control`. Concrete classes `final`. Protected members with trailing underscore and `this->`. Passes the repo's clang-format and clang-tidy, which are copies of upstream's. |
| C-2 | No heap allocation after `setup()`. Equipment, schedule and window lists are fixed-size containers sized by codegen. No `std::string`, `std::vector` growth, `std::map` or `std::function` in the runtime path. Strings are flash literals. |
| C-3 | Control logic (schedule evaluation, demand resolution, state machines) is written as plain classes that take the current time as an argument and touch no hardware. This makes them unit-testable on the host platform. |
| C-4 | Platform independent: builds on ESP32 (IDF and Arduino), ESP8266, RP2040 and host. No ESP-IDF calls. |
| C-5 | Optional features compile out. A config with no power sensors does not pull in `sensor`. Guarded with `USE_*` defines; `AUTO_LOAD` kept minimal. |
| C-6 | The hub does its work on a fixed tick (1 s) through the scheduler, not on every `loop()`. |
| C-7 | Validation happens at config time wherever possible: dependency cycles, overlapping windows, heater without pump, schedule without time source, duplicate names. Cross-component checks use `FINAL_VALIDATE_SCHEMA`. |
| C-8 | Complete `dump_config()` for hub and every entity. Timeouts and thresholds are all configurable with documented defaults; no magic numbers in code. |
| C-9 | Automations are registered the upstream way, with typed triggers, actions and conditions. |
| C-10 | Tests: component YAML build tests for a minimal config, a full config and a no-heater config; host unit tests for C-3 covering schedule edges (midnight, `24:00`, DST, days of week), dependency ordering, lead and run-on times, `not_running_action` in both settings, current without flow, fault retry and latch, heater interlock, settle and cooldown. |
| C-11 | `README.md` in the component directory, structured like an esphome.io component page. Kept in sync with the schema. The component is held to upstream standards but is not being submitted upstream, so there is no esphome.io docs page. |
| C-12 | `pool_controller` stays in the repo untouched until `pool-controller` has run stably, then it and `devices/pool.yaml` are removed in one change. |

---

## 10. Future display link

Not built now. The design reserves the following so it can be added without touching control logic:

- Everything the display will show is available from the hub as state plus a change callback: per-equipment status, running, problem, mode, schedule, heater target and temperatures.
- Everything the display will do is a hub call that also exists as an action: set mode, select schedule, set heater target and mode, timed run, reset fault, service mode.
- The link itself would be a separate component on each side. Core's `packet_transport` over UART already carries sensor and binary sensor state between two ESPHome nodes and is a candidate for the status direction. Commands need a small custom protocol or a second transport.
- RS485 is taken by the power meter, so the display link uses a second UART on header pins GPIO43/44, which are kept free for it.

---

## 11. Suggested build order

1. **Device bring-up with no component.** `pool-controller.yaml` with relays as plain test switches, flow inputs, EZO sensors, PZEM, RTC, sub-devices. Proves the hardware and the I2C and RS485 wiring on their own. If this is not stable for a few days, nothing built on it will be.
2. **Pumps.** Hub, pump state machine, modes, `requires`, flow faults, status, schedules.
3. **Heater.** Climate, interlock, settle time, cooldown.
4. **Should items.** Power checks, gated sensors, runtime statistics, timed run, return-temperature checks.
5. **Retire** `pool_controller` and the old `pool` device.

---

## 12. Decisions and open questions

### Decided

| Decision | Outcome |
|---|---|
| Board | Waveshare ESP32-S3-ETH-8DI-8RO. Flow switches on DI7 and DI8. |
| Sub-device placement | As in section 3: PZEM power, current and energy under each pump; supply voltage and Service Mode on the main controller. |
| Duty cycle | Derived from the clock (SC-3). Missed minutes are not made up. |
| Anomaly detection | Dropped from this component. May return as a separate observer once control is stable. |
| Pump switching | Board relays drive contactors. |
| EZO I2C bus | Own bus on header pins GPIO1/GPIO2, separate from the relay expander and RTC. |
| Running state | Flow sensor, else current sensor, else relay state (P-7). |
| Upstream timing, pumps | `lead_time` and `run_on_time`, 5 s each. |
| Upstream timing, heaters | `settle_time` (60 s) and `cooldown_time` (10 min) instead of lead and run-on. |
| Heater and pump | `start_pump` option, default `false` (H-9). |
| Pump not running | `not_running_action`, default `warn`, for flow and current proof alike (P-8). |
| Current without flow | Always a fault that stops the pump, on pumps with both sensors (P-8a). |
| Upstream submission | Not planned. Upstream standards still apply. |
| Freeze protection | Not needed; pool is winterized. Moved to Later. |
| Spare relays and inputs | Unused for now. Fill valve or dosing pump would be a later equipment type. |

### Still open

Nothing. The settle time default of 60 s is my figure, not one you gave; change it if your plumbing needs longer.
