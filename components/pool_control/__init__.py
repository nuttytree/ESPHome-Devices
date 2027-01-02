"""Pool equipment control: pumps and heaters with schedules, dependencies and safety checks.

The hub owns the pumps and heaters. Their entities are in the platform files next to this one,
and the control logic is in pool_core.cpp, which is unit tested on its own.
"""

from dataclasses import dataclass, field
import re
from typing import Any

from esphome import automation
import esphome.codegen as cg
from esphome.components import binary_sensor, output, sensor, time
from esphome.components.const import CONF_TEMPERATURE_SENSOR
import esphome.config_validation as cv
from esphome.const import (
    CONF_DAYS_OF_WEEK,
    CONF_DURATION,
    CONF_ID,
    CONF_MODE,
    CONF_NAME,
    CONF_ON_STATE,
    CONF_OUTPUT,
    CONF_TIME_ID,
)
from esphome.core import ID, core_data_accessor
from esphome.helpers import fnv1a_32bit_hash
from esphome.types import ConfigType

CODEOWNERS = ["@nuttytree"]
DEPENDENCIES = ["output"]
DOMAIN = "pool_control"

CONF_BOOT_DELAY = "boot_delay"
CONF_COOLDOWN_TIME = "cooldown_time"
CONF_CURRENT_ON_THRESHOLD = "current_on_threshold"
CONF_CURRENT_SENSOR = "current_sensor"
CONF_END = "end"
CONF_FEEDBACK_SENSOR = "feedback_sensor"
CONF_FEEDBACK_TIMEOUT = "feedback_timeout"
CONF_FLOW_SENSOR = "flow_sensor"
CONF_HEAT_DEADBAND = "heat_deadband"
CONF_HEAT_OVERRUN = "heat_overrun"
CONF_HEATER_ID = "heater_id"
CONF_HEATERS = "heaters"
CONF_IGNITION_TIMEOUT = "ignition_timeout"
CONF_INTERLOCKS = "interlocks"
CONF_LEAD_TIME = "lead_time"
CONF_LOSS_TIMEOUT = "loss_timeout"
CONF_MAX_HEATING_TIME = "max_heating_time"
CONF_MAX_RETRIES = "max_retries"
CONF_MAX_RETURN_TEMPERATURE = "max_return_temperature"
CONF_MIN_OFF_TIME = "min_off_time"
CONF_MIN_ON_TIME = "min_on_time"
CONF_MIN_TEMPERATURE_RISE = "min_temperature_rise"
CONF_MINUTES_PER_HOUR = "minutes_per_hour"
CONF_NOT_HEATING_ACTION = "not_heating_action"
CONF_NOT_RUNNING_ACTION = "not_running_action"
CONF_ON_FAULT = "on_fault"
CONF_ON_WARNING = "on_warning"
CONF_POOL_CONTROL_ID = "pool_control_id"
CONF_PRIME_TIMEOUT = "prime_timeout"
CONF_PUMP = "pump"
CONF_PUMP_ID = "pump_id"
CONF_PUMPS = "pumps"
CONF_REQUIRES = "requires"
CONF_RETRY_DELAY = "retry_delay"
CONF_RETURN_SENSOR_LOST_ACTION = "return_sensor_lost_action"
CONF_RETURN_TEMPERATURE_SENSOR = "return_temperature_sensor"
CONF_RUN_ON_TIME = "run_on_time"
CONF_SCHEDULE_OFFSET = "schedule_offset"
CONF_SCHEDULES = "schedules"
CONF_SENSOR_TIMEOUT = "sensor_timeout"
CONF_SETTLE_TIME = "settle_time"
CONF_START = "start"
CONF_START_PUMP = "start_pump"
CONF_TEMPERATURE_TIMEOUT = "temperature_timeout"
CONF_UNEXPECTED_CURRENT_TIMEOUT = "unexpected_current_timeout"
CONF_UNEXPECTED_FLOW_TIMEOUT = "unexpected_flow_timeout"
CONF_WINDOWS = "windows"

MINUTES_PER_DAY = 24 * 60
EVERY_DAY = 0x7F
# The pump stores its schedule and window counts in a byte
MAX_SCHEDULES = 16
MAX_WINDOWS = 64

pool_control_ns = cg.esphome_ns.namespace("pool_control")
PoolControl = pool_control_ns.class_("PoolControl", cg.Component)
Equipment = pool_control_ns.class_("Equipment")
Pump = pool_control_ns.class_("Pump", Equipment)
Heater = pool_control_ns.class_("Heater", Equipment)
PumpMode = pool_control_ns.enum("PumpMode", is_class=True)
NotRunningAction = pool_control_ns.enum("NotRunningAction", is_class=True)

# In the order of the PumpMode enum; the mode select passes the index on.
PUMP_MODE_OPTIONS = ["Off", "Auto", "On"]
PUMP_MODES = {
    "OFF": PumpMode.OFF,
    "AUTO": PumpMode.AUTO,
    "ON": PumpMode.ON,
}
NOT_RUNNING_ACTIONS = {
    "WARN": NotRunningAction.WARN,
    "FAULT": NotRunningAction.FAULT,
}


@dataclass
class PoolControlData:
    """What the platforms need to know about the hub's pumps."""

    # Pump id -> the names of its schedules, in order
    schedules: dict[str, list[str]] = field(default_factory=dict)


_get_data = core_data_accessor(DOMAIN, PoolControlData)


def pump_schedule_names(pump_id: ID) -> list[str]:
    """The names of a pump's schedules, in the order of their index. Empty when it has none."""
    return _get_data().schedules.get(pump_id.id, [])


def _time_of_day(*, allow_midnight_end: bool = False):
    """Validate a time of day and return it as minutes since midnight."""
    limit = MINUTES_PER_DAY if allow_midnight_end else MINUTES_PER_DAY - 1
    latest = "24:00" if allow_midnight_end else "23:59"

    def validate(value: Any) -> int:
        if isinstance(value, int) and not isinstance(value, bool):
            # YAML reads an unquoted 8:30 as the base 60 number 510, which is the minute we want.
            # Anything below 1:00 never arrives that way, so a small number is a mistake.
            if value < 60:
                raise cv.Invalid(f"Write the time as HH:MM in quotes, got {value}")
            minutes = value
        else:
            match = re.fullmatch(r"(\d{1,2}):(\d{2})", cv.string(value).strip())
            if match is None:
                raise cv.Invalid(f"Write the time as HH:MM, got '{value}'")
            if int(match[2]) > 59:
                raise cv.Invalid(f"Minutes must be 00 to 59, got '{value}'")
            minutes = int(match[1]) * 60 + int(match[2])
        if minutes > limit:
            raise cv.Invalid(f"The time must be no later than {latest}")
        return minutes

    return validate


def _format_time(minutes: int) -> str:
    return f"{minutes // 60:02d}:{minutes % 60:02d}"


def _days_mask(window: ConfigType) -> int:
    """Bit 0 is Sunday, as in the ScheduleWindow struct."""
    days = window.get(CONF_DAYS_OF_WEEK)
    if days is None:
        return EVERY_DAY
    mask = 0
    for day in days:
        mask |= 1 << (day - 1)
    return mask


def _validate_window(window: ConfigType) -> ConfigType:
    if window[CONF_START] >= window[CONF_END]:
        raise cv.Invalid(
            f"start ({_format_time(window[CONF_START])}) must be before "
            f"end ({_format_time(window[CONF_END])}); a window cannot cross midnight, "
            "use one window up to 24:00 and another from 00:00"
        )
    return window


def _validate_schedule(schedule: ConfigType) -> ConfigType:
    windows = schedule[CONF_WINDOWS]
    for i, a in enumerate(windows):
        for j, b in enumerate(windows[i + 1 :], start=i + 1):
            if (
                a[CONF_START] < b[CONF_END]
                and b[CONF_START] < a[CONF_END]
                and _days_mask(a) & _days_mask(b)
            ):
                raise cv.Invalid(
                    f"Window {i + 1} ({_format_time(a[CONF_START])}-{_format_time(a[CONF_END])}) "
                    f"overlaps window {j + 1} ({_format_time(b[CONF_START])}-"
                    f"{_format_time(b[CONF_END])}) on a day they share",
                    path=[CONF_WINDOWS, j],
                )
    return schedule


def _validate_schedules(schedules: list[ConfigType]) -> list[ConfigType]:
    seen: set[str] = set()
    for index, schedule in enumerate(schedules):
        if schedule[CONF_NAME] in seen:
            raise cv.Invalid(
                f"Schedule name '{schedule[CONF_NAME]}' is used more than once",
                path=[index, CONF_NAME],
            )
        seen.add(schedule[CONF_NAME])
    if sum(len(schedule[CONF_WINDOWS]) for schedule in schedules) > MAX_WINDOWS:
        raise cv.Invalid(f"A pump can have at most {MAX_WINDOWS} windows in total")
    return schedules


WINDOW_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Required(CONF_START): _time_of_day(),
            cv.Required(CONF_END): _time_of_day(allow_midnight_end=True),
            cv.Optional(CONF_MINUTES_PER_HOUR, default=60): cv.int_range(min=1, max=60),
            cv.Optional(CONF_DAYS_OF_WEEK): time.DAYS_OF_WEEK_FIELD.validator(),
        }
    ),
    _validate_window,
)

SCHEDULE_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Required(CONF_NAME): cv.All(cv.string_strict, cv.Length(min=1)),
            cv.Required(CONF_WINDOWS): cv.All(
                cv.ensure_list(WINDOW_SCHEMA), cv.Length(min=1)
            ),
        }
    ),
    _validate_schedule,
)

INTERLOCKS_SCHEMA = cv.ensure_list(cv.use_id(binary_sensor.BinarySensor))

# What a pump and a heater have in common besides their output
EQUIPMENT_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_INTERLOCKS): INTERLOCKS_SCHEMA,
        cv.Optional(CONF_FEEDBACK_SENSOR): cv.use_id(binary_sensor.BinarySensor),
        cv.Optional(CONF_FEEDBACK_TIMEOUT): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_ON_STATE): automation.validate_automation({}),
    }
)

# Defaults of options that are only allowed next to the sensor they belong to, so that
# writing one without the sensor is an error and not silently ignored
DEFAULT_FEEDBACK_TIMEOUT_MS = 5000
DEFAULT_MAX_RETURN_TEMPERATURE = 40.0  # 104 °F
DEFAULT_IGNITION_TIMEOUT_MS = 5 * 60 * 1000
DEFAULT_MIN_TEMPERATURE_RISE = 2 / 1.8  # 2 °F


def _requires_key(needed: str, *keys: str):
    """Reject any of `keys` in a config that does not have `needed`."""

    def validate(config: ConfigType) -> ConfigType:
        if needed in config:
            return config
        for key in keys:
            if key in config:
                raise cv.Invalid(f"{key} needs {needed} to be set", path=[key])
        return config

    return validate


PUMP_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ID): cv.declare_id(Pump),
        cv.Required(CONF_OUTPUT): cv.use_id(output.BinaryOutput),
        cv.Optional(CONF_REQUIRES): cv.maybe_simple_value(
            {
                cv.Required(CONF_PUMP): cv.use_id(Pump),
                cv.Optional(
                    CONF_LEAD_TIME, default="5s"
                ): cv.positive_time_period_milliseconds,
                cv.Optional(
                    CONF_RUN_ON_TIME, default="5s"
                ): cv.positive_time_period_milliseconds,
            },
            key=CONF_PUMP,
        ),
        cv.Optional(CONF_FLOW_SENSOR): cv.use_id(binary_sensor.BinarySensor),
        cv.Optional(CONF_CURRENT_SENSOR): cv.use_id(sensor.Sensor),
        cv.Optional(CONF_CURRENT_ON_THRESHOLD, default="0.5A"): cv.All(
            cv.current, cv.Range(min=0.0, min_included=False)
        ),
        cv.Optional(
            CONF_SENSOR_TIMEOUT, default="30s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_NOT_RUNNING_ACTION, default="WARN"): cv.enum(
            NOT_RUNNING_ACTIONS, upper=True
        ),
        cv.Optional(
            CONF_PRIME_TIMEOUT, default="30s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_LOSS_TIMEOUT, default="5s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_RETRY_DELAY, default="5min"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_MAX_RETRIES, default=2): cv.int_range(min=0, max=10),
        cv.Optional(
            CONF_UNEXPECTED_FLOW_TIMEOUT, default="30s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_UNEXPECTED_CURRENT_TIMEOUT, default="30s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_MIN_ON_TIME, default="0s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_MIN_OFF_TIME, default="60s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_SCHEDULE_OFFSET, default="0min"): cv.All(
            cv.positive_time_period_minutes,
            cv.Range(max=cv.TimePeriod(minutes=59)),
        ),
        cv.Optional(CONF_SCHEDULES): cv.All(
            cv.ensure_list(SCHEDULE_SCHEMA),
            cv.Length(min=1, max=MAX_SCHEDULES),
            _validate_schedules,
        ),
    }
).extend(EQUIPMENT_SCHEMA)
PUMP_SCHEMA.add_extra(_requires_key(CONF_FEEDBACK_SENSOR, CONF_FEEDBACK_TIMEOUT))

HEATER_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ID): cv.declare_id(Heater),
        cv.Required(CONF_OUTPUT): cv.use_id(output.BinaryOutput),
        cv.Required(CONF_REQUIRES): cv.use_id(Pump),
        cv.Required(CONF_TEMPERATURE_SENSOR): cv.use_id(sensor.Sensor),
        cv.Optional(
            CONF_TEMPERATURE_TIMEOUT, default="2min"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_SETTLE_TIME, default="60s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_COOLDOWN_TIME, default="10min"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_START_PUMP, default=False): cv.boolean,
        cv.Optional(
            CONF_MIN_ON_TIME, default="3min"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_MIN_OFF_TIME, default="3min"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_HEAT_DEADBAND, default="0.5°F"): cv.All(
            cv.temperature_delta, cv.Range(min=0.0)
        ),
        cv.Optional(CONF_HEAT_OVERRUN, default="0.5°F"): cv.All(
            cv.temperature_delta, cv.Range(min=0.0)
        ),
        cv.Optional(CONF_RETURN_TEMPERATURE_SENSOR): cv.use_id(sensor.Sensor),
        cv.Optional(CONF_MAX_RETURN_TEMPERATURE): cv.temperature,
        cv.Optional(CONF_IGNITION_TIMEOUT): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_MIN_TEMPERATURE_RISE): cv.All(
            cv.temperature_delta, cv.Range(min=0.0)
        ),
        cv.Optional(CONF_NOT_HEATING_ACTION): cv.one_of("warn", "fault", lower=True),
        cv.Optional(CONF_RETURN_SENSOR_LOST_ACTION): cv.one_of(
            "warn", "fault", lower=True
        ),
        cv.Optional(CONF_MAX_HEATING_TIME): cv.All(
            cv.positive_time_period_milliseconds,
            cv.Range(min=cv.TimePeriod(minutes=1)),
        ),
    }
).extend(EQUIPMENT_SCHEMA)
HEATER_SCHEMA.add_extra(_requires_key(CONF_FEEDBACK_SENSOR, CONF_FEEDBACK_TIMEOUT))
HEATER_SCHEMA.add_extra(
    _requires_key(
        CONF_RETURN_TEMPERATURE_SENSOR,
        CONF_MAX_RETURN_TEMPERATURE,
        CONF_IGNITION_TIMEOUT,
        CONF_MIN_TEMPERATURE_RISE,
        CONF_NOT_HEATING_ACTION,
        CONF_RETURN_SENSOR_LOST_ACTION,
    )
)


def _upstream_id(pump: ConfigType) -> str | None:
    requires = pump.get(CONF_REQUIRES)
    return None if requires is None else requires[CONF_PUMP].id


def _sorted_upstream_first(pumps: list[ConfigType]) -> list[ConfigType]:
    """Order the pumps so that each comes after the pump it requires.

    Raises cv.Invalid for a pump that requires itself, directly or through other pumps.
    """
    by_id = {pump[CONF_ID].id: pump for pump in pumps}
    ordered: list[ConfigType] = []
    placed: set[str] = set()
    for index, pump in enumerate(pumps):
        chain: list[ConfigType] = []
        visiting: set[str] = set()
        current: ConfigType | None = pump
        while current is not None and current[CONF_ID].id not in placed:
            pump_id = current[CONF_ID].id
            if pump_id in visiting:
                raise cv.Invalid(
                    f"Pump '{pump[CONF_ID].id}' requires itself through '{pump_id}'; "
                    "the pumps that require each other must not form a loop",
                    path=[CONF_PUMPS, index, CONF_REQUIRES],
                )
            visiting.add(pump_id)
            chain.append(current)
            # A reference to something that is not a pump of this hub is reported by the
            # id check that follows validation, so it only ends the chain here.
            current = by_id.get(_upstream_id(current))
        for item in reversed(chain):
            placed.add(item[CONF_ID].id)
            ordered.append(item)
    return ordered


def _validate_hub(config: ConfigType) -> ConfigType:
    pumps = config[CONF_PUMPS]
    _sorted_upstream_first(pumps)
    if CONF_TIME_ID not in config:
        for index, pump in enumerate(pumps):
            if CONF_SCHEDULES in pump:
                raise cv.Invalid(
                    "Schedules need the time of day: set time_id on pool_control",
                    path=[CONF_PUMPS, index, CONF_SCHEDULES],
                )
    return config


def _record_schedules(config: ConfigType) -> ConfigType:
    """Keep the schedule names where the select platform can find them."""
    data = _get_data()
    for pump in config[CONF_PUMPS]:
        data.schedules[pump[CONF_ID].id] = [
            schedule[CONF_NAME] for schedule in pump.get(CONF_SCHEDULES, [])
        ]
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(PoolControl),
            cv.Optional(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
            cv.Optional(
                CONF_BOOT_DELAY, default="30s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_INTERLOCKS): INTERLOCKS_SCHEMA,
            cv.Required(CONF_PUMPS): cv.All(
                cv.ensure_list(PUMP_SCHEMA), cv.Length(min=1, max=16)
            ),
            cv.Optional(CONF_HEATERS): cv.All(
                cv.ensure_list(HEATER_SCHEMA), cv.Length(min=1, max=8)
            ),
            cv.Optional(CONF_ON_FAULT): automation.validate_automation({}),
            cv.Optional(CONF_ON_WARNING): automation.validate_automation({}),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _validate_hub,
    _record_schedules,
)


async def _interlocks(config: ConfigType) -> list[cg.MockObj] | None:
    if CONF_INTERLOCKS not in config:
        return None
    return [await cg.get_variable(interlock) for interlock in config[CONF_INTERLOCKS]]


async def _equipment_to_code(var: cg.MockObj, config: ConfigType) -> None:
    """The options a pump and a heater share."""
    await cg.add_variable(var.set_output, config[CONF_OUTPUT])
    cg.add_optional(var.set_interlocks, await _interlocks(config))
    if CONF_FEEDBACK_SENSOR in config:
        await cg.add_variable(var.set_feedback_sensor, config[CONF_FEEDBACK_SENSOR])
        timeout = config.get(CONF_FEEDBACK_TIMEOUT)
        cg.add(
            var.set_feedback_timeout(
                DEFAULT_FEEDBACK_TIMEOUT_MS
                if timeout is None
                else timeout.total_milliseconds
            )
        )
    for conf in config.get(CONF_ON_STATE, []):
        await automation.build_callback_automation(
            var, "add_on_state_callback", [(cg.const_char_ptr, "status")], conf
        )


async def _pump_to_code(hub: cg.MockObj, config: ConfigType) -> None:
    pump_id: ID = config[CONF_ID]
    var = cg.new_Pvariable(pump_id)
    cg.add(var.set_parent(hub))
    cg.add(var.set_name(pump_id.id))
    # The saved mode, schedule and latched fault follow the id, like an entity's state does
    cg.add(var.set_preference_key(fnv1a_32bit_hash(f"{DOMAIN}.pump.{pump_id.id}")))
    await _equipment_to_code(var, config)
    if (requires := config.get(CONF_REQUIRES)) is not None:
        await cg.add_variable(var.set_upstream, requires[CONF_PUMP])
        cg.add(var.set_lead_time(requires[CONF_LEAD_TIME].total_milliseconds))
        cg.add(var.set_run_on_time(requires[CONF_RUN_ON_TIME].total_milliseconds))
    await cg.add_variable(var.set_flow_sensor, config.get(CONF_FLOW_SENSOR))
    if CONF_CURRENT_SENSOR in config:
        await cg.add_variable(var.set_current_sensor, config[CONF_CURRENT_SENSOR])
        cg.add(var.set_current_on_threshold(config[CONF_CURRENT_ON_THRESHOLD]))
    cg.add(var.set_sensor_timeout(config[CONF_SENSOR_TIMEOUT].total_milliseconds))
    cg.add(var.set_not_running_action(config[CONF_NOT_RUNNING_ACTION]))
    cg.add(var.set_prime_timeout(config[CONF_PRIME_TIMEOUT].total_milliseconds))
    cg.add(var.set_loss_timeout(config[CONF_LOSS_TIMEOUT].total_milliseconds))
    cg.add(var.set_retry_delay(config[CONF_RETRY_DELAY].total_milliseconds))
    cg.add(var.set_max_retries(config[CONF_MAX_RETRIES]))
    cg.add(
        var.set_unexpected_flow_timeout(
            config[CONF_UNEXPECTED_FLOW_TIMEOUT].total_milliseconds
        )
    )
    cg.add(
        var.set_unexpected_current_timeout(
            config[CONF_UNEXPECTED_CURRENT_TIMEOUT].total_milliseconds
        )
    )
    cg.add(var.set_min_on_time(config[CONF_MIN_ON_TIME].total_milliseconds))
    cg.add(var.set_min_off_time(config[CONF_MIN_OFF_TIME].total_milliseconds))
    cg.add(var.set_schedule_offset(config[CONF_SCHEDULE_OFFSET].total_minutes))
    schedules = config.get(CONF_SCHEDULES, [])
    cg.add(var.set_schedule_count(len(schedules)))
    for index, schedule in enumerate(schedules):
        for window in schedule[CONF_WINDOWS]:
            cg.add(
                var.add_window(
                    index,
                    window[CONF_START],
                    window[CONF_END],
                    window[CONF_MINUTES_PER_HOUR],
                    _days_mask(window),
                )
            )
    cg.add(hub.register_pump(var))


async def _heater_to_code(hub: cg.MockObj, config: ConfigType) -> None:
    heater_id: ID = config[CONF_ID]
    var = cg.new_Pvariable(heater_id)
    cg.add(var.set_parent(hub))
    cg.add(var.set_name(heater_id.id))
    # A latched fault follows the id, like an entity's state does
    cg.add(var.set_preference_key(fnv1a_32bit_hash(f"{DOMAIN}.heater.{heater_id.id}")))
    await _equipment_to_code(var, config)
    await cg.add_variable(var.set_upstream, config[CONF_REQUIRES])
    await cg.add_variable(var.set_temperature_sensor, config[CONF_TEMPERATURE_SENSOR])
    cg.add(
        var.set_temperature_timeout(config[CONF_TEMPERATURE_TIMEOUT].total_milliseconds)
    )
    cg.add(var.set_settle_time(config[CONF_SETTLE_TIME].total_milliseconds))
    cg.add(var.set_cooldown_time(config[CONF_COOLDOWN_TIME].total_milliseconds))
    cg.add(var.set_start_pump(config[CONF_START_PUMP]))
    cg.add(var.set_min_on_time(config[CONF_MIN_ON_TIME].total_milliseconds))
    cg.add(var.set_min_off_time(config[CONF_MIN_OFF_TIME].total_milliseconds))
    cg.add(var.set_heat_deadband(config[CONF_HEAT_DEADBAND]))
    cg.add(var.set_heat_overrun(config[CONF_HEAT_OVERRUN]))
    if CONF_RETURN_TEMPERATURE_SENSOR in config:
        await cg.add_variable(
            var.set_return_temperature_sensor, config[CONF_RETURN_TEMPERATURE_SENSOR]
        )
        cg.add(
            var.set_max_return_temperature(
                config.get(CONF_MAX_RETURN_TEMPERATURE, DEFAULT_MAX_RETURN_TEMPERATURE)
            )
        )
        ignition = config.get(CONF_IGNITION_TIMEOUT)
        cg.add(
            var.set_ignition_timeout(
                DEFAULT_IGNITION_TIMEOUT_MS
                if ignition is None
                else ignition.total_milliseconds
            )
        )
        cg.add(
            var.set_min_temperature_rise(
                config.get(CONF_MIN_TEMPERATURE_RISE, DEFAULT_MIN_TEMPERATURE_RISE)
            )
        )
        cg.add(
            var.set_not_heating_fault(
                config.get(CONF_NOT_HEATING_ACTION, "warn") == "fault"
            )
        )
        cg.add(
            var.set_return_sensor_lost_fault(
                config.get(CONF_RETURN_SENSOR_LOST_ACTION, "warn") == "fault"
            )
        )
    if (max_heating := config.get(CONF_MAX_HEATING_TIME)) is not None:
        cg.add(var.set_max_heating_time(max_heating.total_milliseconds))
    cg.add(hub.register_heater(var))


async def to_code(config: ConfigType) -> None:
    pumps = _sorted_upstream_first(config[CONF_PUMPS])
    heaters = config.get(CONF_HEATERS, [])

    # These size the arrays in pool_core.h
    cg.add_define("POOL_CONTROL_PUMP_COUNT", len(pumps))
    cg.add_define("POOL_CONTROL_HEATER_COUNT", max(1, len(heaters)))
    cg.add_define(
        "POOL_CONTROL_MAX_WINDOWS",
        max(
            [
                1,
                *(
                    sum(
                        len(schedule[CONF_WINDOWS]) for schedule in pump[CONF_SCHEDULES]
                    )
                    for pump in pumps
                    if CONF_SCHEDULES in pump
                ),
            ]
        ),
    )
    if heaters:
        cg.add_define("USE_POOL_CONTROL_HEATER")

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_boot_delay(config[CONF_BOOT_DELAY].total_milliseconds))
    await cg.add_variable(var.set_time, config.get(CONF_TIME_ID))
    cg.add_optional(var.set_interlocks, await _interlocks(config))

    # The core decides the pumps in this order, so a pump must follow the pump it requires
    for pump in pumps:
        await _pump_to_code(var, pump)
    for heater in heaters:
        await _heater_to_code(var, heater)

    trigger_args = [(cg.const_char_ptr, "device"), (cg.const_char_ptr, "reason")]
    for conf in config.get(CONF_ON_FAULT, []):
        await automation.build_callback_automation(
            var, "add_on_fault_callback", trigger_args, conf
        )
    for conf in config.get(CONF_ON_WARNING, []):
        await automation.build_callback_automation(
            var, "add_on_warning_callback", trigger_args, conf
        )


PUMP_ACTION_SCHEMA = automation.maybe_simple_id(
    {
        cv.Required(CONF_ID): cv.use_id(Pump),
    }
)

automation.register_apply_action(
    "pool_control.pump.set_mode",
    cv.Schema(
        {
            cv.Required(CONF_ID): cv.use_id(Pump),
            cv.Required(CONF_MODE): cv.templatable(cv.enum(PUMP_MODES, upper=True)),
        }
    ),
    automation.ApplyField(CONF_MODE, "command_mode", PumpMode),
)

automation.register_apply_action(
    "pool_control.pump.run_for",
    cv.Schema(
        {
            cv.Required(CONF_ID): cv.use_id(Pump),
            cv.Required(CONF_DURATION): cv.templatable(
                cv.positive_time_period_milliseconds
            ),
        }
    ),
    automation.ApplyField(CONF_DURATION, "command_run_for", cg.uint32),
)

automation.register_apply_action(
    "pool_control.pump.reset_fault",
    PUMP_ACTION_SCHEMA,
    automation.ApplyCall("command_reset_fault()"),
)

HEATER_ACTION_SCHEMA = automation.maybe_simple_id(
    {
        cv.Required(CONF_ID): cv.use_id(Heater),
    }
)

automation.register_apply_action(
    "pool_control.heater.reset_fault",
    HEATER_ACTION_SCHEMA,
    automation.ApplyCall("command_reset_fault()"),
)

automation.register_apply_condition(
    "pool_control.heater.has_fault",
    HEATER_ACTION_SCHEMA,
    "has_fault()",
)

automation.register_apply_action(
    "pool_control.stop_all",
    cv.Schema(
        {
            cv.GenerateID(): cv.use_id(PoolControl),
        }
    ),
    automation.ApplyCall("command_stop_all()"),
)

automation.register_apply_condition(
    "pool_control.pump.is_running",
    PUMP_ACTION_SCHEMA,
    "running()",
)

automation.register_apply_condition(
    "pool_control.pump.has_fault",
    PUMP_ACTION_SCHEMA,
    "has_fault()",
)
