import uuid

from esphome import automation
import esphome.codegen as cg
from esphome.components import (
    binary_sensor,
    button,
    output,
    select as esphome_select,
    sensor,
    switch as esphome_switch,
    text_sensor,
)
import esphome.config_validation as cv
from esphome.const import (
    CONF_NAME,
    CONF_OUTPUT,
    DEVICE_CLASS_PROBLEM,
    ENTITY_CATEGORY_DIAGNOSTIC,
)
from esphome.core import TimePeriod
from esphome.cpp_generator import MockObj
from esphome.types import ConfigType

from ..const import (
    CONF_ANOMALY_BASELINE_RESET_BUTTON,
    CONF_ANOMALY_DETECTION_SWITCH,
    CONF_ANOMALY_REASON_TEXT_SENSOR,
    CONF_ANOMALY_STATUS_BINARY_SENSOR,
    CONF_ANOMALY_THRESHOLD_PCT,
    CONF_CURRENT_ON_THRESHOLD,
    CONF_CURRENT_SENSOR,
    CONF_CURRENT_STALE_BINARY_SENSOR,
    CONF_CURRENT_TIMEOUT,
    CONF_END_TIME,
    CONF_FLOW_LOSS_BINARY_SENSOR,
    CONF_FLOW_SENSOR,
    CONF_FLOW_TIMEOUT,
    CONF_LEARNING_SAMPLES,
    CONF_MINUTES_PER_HOUR,
    CONF_NO_CURRENT_BINARY_SENSOR,
    CONF_ON_ANOMALY,
    CONF_RUNTIMES,
    CONF_SCHEDULE_SELECT,
    CONF_SCHEDULES,
    CONF_START_TIME,
    CONF_UNEXPECTED_FLOW_BINARY_SENSOR,
)
from .schedule import (
    SCHEDULE_SCHEMA,
    _days_to_mask,
    _time_to_minutes,
    _validate_unique_schedule_names,
)
from .types import (
    AuxiliaryPumpSwitch,
    PrimaryPumpSwitch,
    PumpAnomalyReasonTextSensor,
    PumpAnomalyStatusBinarySensor,
    PumpAnomalySwitch,
    PumpCurrentStaleBinarySensor,
    PumpFlowLossBinarySensor,
    PumpNoCurrentBinarySensor,
    PumpUnexpectedFlowBinarySensor,
    ScheduleSelect,
)

DEFAULT_ANOMALY_DETECTION_SWITCH_PREFIX = (
    "__pool_controller_anomaly_detection_switch_default_name__"
)
DEFAULT_ANOMALY_STATUS_BINARY_SENSOR_PREFIX = (
    "__pool_controller_anomaly_status_binary_sensor_default_name__"
)
DEFAULT_ANOMALY_REASON_TEXT_SENSOR_PREFIX = (
    "__pool_controller_anomaly_reason_text_sensor_default_name__"
)
DEFAULT_ANOMALY_BASELINE_RESET_BUTTON_PREFIX = (
    "__pool_controller_anomaly_baseline_reset_button_default_name__"
)
DEFAULT_NO_CURRENT_BINARY_SENSOR_PREFIX = (
    "__pool_controller_no_current_binary_sensor_default_name__"
)
DEFAULT_CURRENT_STALE_BINARY_SENSOR_PREFIX = (
    "__pool_controller_current_stale_binary_sensor_default_name__"
)
DEFAULT_FLOW_LOSS_BINARY_SENSOR_PREFIX = (
    "__pool_controller_flow_loss_binary_sensor_default_name__"
)
DEFAULT_UNEXPECTED_FLOW_BINARY_SENSOR_PREFIX = (
    "__pool_controller_unexpected_flow_binary_sensor_default_name__"
)


def _validate_sensor_config(config: ConfigType) -> ConfigType:
    """Require current_sensor when any feature that reads current is enabled."""
    needs_sensor = bool(config.get(CONF_ON_ANOMALY))
    if needs_sensor and CONF_CURRENT_SENSOR not in config:
        raise cv.Invalid(
            "current_sensor is required when on_anomaly is configured",
            path=[CONF_CURRENT_SENSOR],
        )
    return config


# ── Per-pump schema (shared by primary and auxiliary) ──────────────────────────

PUMP_SCHEMA = {
    cv.Required(CONF_OUTPUT): cv.use_id(output.BinaryOutput),
    cv.Optional(CONF_SCHEDULES, default=[]): cv.All(
        cv.ensure_list(SCHEDULE_SCHEMA),
        _validate_unique_schedule_names,
    ),
    cv.Required(CONF_SCHEDULE_SELECT): esphome_select.select_schema(ScheduleSelect),
    cv.Optional(CONF_CURRENT_SENSOR): cv.use_id(sensor.Sensor),
    cv.Optional(
        CONF_ANOMALY_DETECTION_SWITCH,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_ANOMALY_DETECTION_SWITCH_PREFIX}{uuid.uuid4()}"
        },
    ): esphome_switch.switch_schema(
        PumpAnomalySwitch,
        default_restore_mode="RESTORE_DEFAULT_ON",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:alert-circle-outline",
    ),
    cv.Optional(
        CONF_ANOMALY_BASELINE_RESET_BUTTON,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_ANOMALY_BASELINE_RESET_BUTTON_PREFIX}{uuid.uuid4()}"
        },
    ): button.button_schema(
        button.ApplyButton,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:restart-alert",
    ),
    cv.Optional(
        CONF_ANOMALY_STATUS_BINARY_SENSOR,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_ANOMALY_STATUS_BINARY_SENSOR_PREFIX}{uuid.uuid4()}"
        },
    ): binary_sensor.binary_sensor_schema(
        PumpAnomalyStatusBinarySensor,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:alert-octagon",
    ),
    cv.Optional(
        CONF_ANOMALY_REASON_TEXT_SENSOR,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_ANOMALY_REASON_TEXT_SENSOR_PREFIX}{uuid.uuid4()}"
        },
    ): text_sensor.text_sensor_schema(
        PumpAnomalyReasonTextSensor,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:text-box-search-outline",
    ),
    cv.Optional(CONF_CURRENT_ON_THRESHOLD, default=0.5): cv.positive_float,
    cv.Optional(
        CONF_NO_CURRENT_BINARY_SENSOR,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_NO_CURRENT_BINARY_SENSOR_PREFIX}{uuid.uuid4()}"
        },
    ): binary_sensor.binary_sensor_schema(
        PumpNoCurrentBinarySensor,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:flash-off",
    ),
    cv.Optional(CONF_CURRENT_TIMEOUT, default="30s"): cv.All(
        cv.positive_time_period_milliseconds,
        cv.Range(min=cv.TimePeriod(seconds=1)),
    ),
    cv.Optional(
        CONF_CURRENT_STALE_BINARY_SENSOR,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_CURRENT_STALE_BINARY_SENSOR_PREFIX}{uuid.uuid4()}"
        },
    ): binary_sensor.binary_sensor_schema(
        PumpCurrentStaleBinarySensor,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:help-network-outline",
    ),
    cv.Optional(CONF_ANOMALY_THRESHOLD_PCT, default=10): cv.int_range(min=1, max=100),
    cv.Optional(CONF_LEARNING_SAMPLES, default=200): cv.int_range(min=10, max=10000),
    cv.Optional(CONF_ON_ANOMALY): automation.validate_automation({}),
    cv.Optional(CONF_FLOW_SENSOR): cv.use_id(binary_sensor.BinarySensor),
    cv.Optional(CONF_FLOW_TIMEOUT, default="2s"): cv.positive_time_period_milliseconds,
    cv.Optional(
        CONF_FLOW_LOSS_BINARY_SENSOR,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_FLOW_LOSS_BINARY_SENSOR_PREFIX}{uuid.uuid4()}"
        },
    ): binary_sensor.binary_sensor_schema(
        PumpFlowLossBinarySensor,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:water-alert",
    ),
    cv.Optional(
        CONF_UNEXPECTED_FLOW_BINARY_SENSOR,
        default=lambda: {
            CONF_NAME: f"{DEFAULT_UNEXPECTED_FLOW_BINARY_SENSOR_PREFIX}{uuid.uuid4()}"
        },
    ): binary_sensor.binary_sensor_schema(
        PumpUnexpectedFlowBinarySensor,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        device_class=DEVICE_CLASS_PROBLEM,
        icon="mdi:water-alert-outline",
    ),
}

PRIMARY_PUMP_SCHEMA = cv.All(
    esphome_switch.switch_schema(PrimaryPumpSwitch)
    .extend({cv.GenerateID(): cv.declare_id(PrimaryPumpSwitch)})
    .extend(PUMP_SCHEMA),
    _validate_sensor_config,
)

AUX_PUMP_SCHEMA = cv.All(
    esphome_switch.switch_schema(AuxiliaryPumpSwitch)
    .extend({cv.GenerateID(): cv.declare_id(AuxiliaryPumpSwitch)})
    .extend(PUMP_SCHEMA),
    _validate_sensor_config,
)


# ── Codegen helpers ────────────────────────────────────────────────────────────


def _named_conf(
    pump_config: ConfigType, key: str, default_prefix: str, suffix: str
) -> ConfigType:
    """Return a child entity's config, naming it after the pump if it has no name."""
    conf = pump_config[key]
    if conf.get(CONF_NAME, "").startswith(default_prefix):
        conf[CONF_NAME] = f"{pump_config[CONF_NAME]} {suffix}"
    return conf


async def _new_problem_sensor(
    pump_config: ConfigType, key: str, default_prefix: str, suffix: str
) -> MockObj:
    """Create and register one of the pump's problem binary sensors."""
    conf = _named_conf(pump_config, key, default_prefix, suffix)
    var = await binary_sensor.new_binary_sensor(conf)
    await cg.register_component(var, conf)
    return var


async def _current_to_code(var: MockObj, pump_config: ConfigType) -> None:
    """Emit the current sensor and everything that depends on it."""
    await cg.add_variable(var.set_current_sensor, pump_config[CONF_CURRENT_SENSOR])
    cg.add(var.set_current_on_threshold(pump_config[CONF_CURRENT_ON_THRESHOLD]))
    cg.add(var.set_current_timeout_ms(pump_config[CONF_CURRENT_TIMEOUT]))
    cg.add(var.set_anomaly_threshold_pct(pump_config[CONF_ANOMALY_THRESHOLD_PCT]))
    cg.add(var.set_learning_samples(pump_config[CONF_LEARNING_SAMPLES]))

    switch_conf = _named_conf(
        pump_config,
        CONF_ANOMALY_DETECTION_SWITCH,
        DEFAULT_ANOMALY_DETECTION_SWITCH_PREFIX,
        "Anomaly Detection",
    )
    detection_switch = await esphome_switch.new_switch(switch_conf)
    await cg.register_component(detection_switch, switch_conf)
    cg.add(detection_switch.set_pump(var))

    # The press is never refused: the capture rules (a complete run, and with a
    # flow sensor, flow present) keep the new baseline clean, not the button.
    reset_conf = _named_conf(
        pump_config,
        CONF_ANOMALY_BASELINE_RESET_BUTTON,
        DEFAULT_ANOMALY_BASELINE_RESET_BUTTON_PREFIX,
        "Reset Anomaly Baseline",
    )
    buttons = button.sub_buttons(pump_config, parent=var)
    await buttons.create(reset_conf, None, apply="reset_anomaly_baseline()")

    status_sensor = await _new_problem_sensor(
        pump_config,
        CONF_ANOMALY_STATUS_BINARY_SENSOR,
        DEFAULT_ANOMALY_STATUS_BINARY_SENSOR_PREFIX,
        "Anomaly Status",
    )
    cg.add(var.set_anomaly_status_binary_sensor(status_sensor))

    reason_conf = _named_conf(
        pump_config,
        CONF_ANOMALY_REASON_TEXT_SENSOR,
        DEFAULT_ANOMALY_REASON_TEXT_SENSOR_PREFIX,
        "Anomaly Reason",
    )
    reason_sensor = await text_sensor.new_text_sensor(reason_conf)
    await cg.register_component(reason_sensor, reason_conf)
    cg.add(var.set_anomaly_reason_text_sensor(reason_sensor))

    for conf in pump_config.get(CONF_ON_ANOMALY, []):
        await automation.build_callback_automation(
            var, "add_on_anomaly_callback", [(cg.StringRef, "x")], conf
        )

    no_current_sensor = await _new_problem_sensor(
        pump_config,
        CONF_NO_CURRENT_BINARY_SENSOR,
        DEFAULT_NO_CURRENT_BINARY_SENSOR_PREFIX,
        "No Current",
    )
    cg.add(var.set_no_current_binary_sensor(no_current_sensor))

    stale_sensor = await _new_problem_sensor(
        pump_config,
        CONF_CURRENT_STALE_BINARY_SENSOR,
        DEFAULT_CURRENT_STALE_BINARY_SENSOR_PREFIX,
        "Current Sensor Stale",
    )
    cg.add(var.set_current_stale_binary_sensor(stale_sensor))


async def _flow_to_code(var: MockObj, pump_config: ConfigType) -> None:
    """Emit the flow sensor and its problem sensors."""
    await cg.add_variable(var.set_flow_sensor, pump_config[CONF_FLOW_SENSOR])
    cg.add(var.set_flow_timeout_ms(pump_config[CONF_FLOW_TIMEOUT]))

    unexpected_flow_sensor = await _new_problem_sensor(
        pump_config,
        CONF_UNEXPECTED_FLOW_BINARY_SENSOR,
        DEFAULT_UNEXPECTED_FLOW_BINARY_SENSOR_PREFIX,
        "Unexpected Flow",
    )
    cg.add(var.set_unexpected_flow_binary_sensor(unexpected_flow_sensor))

    if CONF_CURRENT_SENSOR in pump_config:
        flow_loss_sensor = await _new_problem_sensor(
            pump_config,
            CONF_FLOW_LOSS_BINARY_SENSOR,
            DEFAULT_FLOW_LOSS_BINARY_SENSOR_PREFIX,
            "Flow Loss",
        )
        cg.add(var.set_flow_loss_binary_sensor(flow_loss_sensor))


async def pump_to_code(
    var: MockObj,
    pump_config: ConfigType,
    delay_ms: TimePeriod,
    disable_sensor: MockObj | None,
    rtc: MockObj,
) -> None:
    """Register a pump switch and emit all its configuration calls."""
    await esphome_switch.register_switch(var, pump_config)
    await cg.register_component(var, pump_config)

    await cg.add_variable(var.set_output, pump_config[CONF_OUTPUT])
    cg.add(var.set_rtc(rtc))
    cg.add(var.set_sequence_delay(delay_ms))

    if disable_sensor is not None:
        cg.add(var.set_disable_pumps_sensor(disable_sensor))

    for schedule in pump_config[CONF_SCHEDULES]:
        cg.add(var.add_schedule(schedule[CONF_NAME]))
        for runtime in schedule[CONF_RUNTIMES]:
            cg.add(
                var.add_runtime_to_last_schedule(
                    _time_to_minutes(runtime[CONF_START_TIME]),
                    _time_to_minutes(runtime[CONF_END_TIME]),
                    runtime[CONF_MINUTES_PER_HOUR],
                    _days_to_mask(runtime),
                )
            )

    if CONF_CURRENT_SENSOR in pump_config:
        await _current_to_code(var, pump_config)
    if CONF_FLOW_SENSOR in pump_config:
        await _flow_to_code(var, pump_config)


async def schedule_select_to_code(
    pump_var: MockObj, pump_config: ConfigType, builtin_last_option: str
) -> None:
    """Create and register the ScheduleSelect entity for a pump."""
    sel_conf = pump_config[CONF_SCHEDULE_SELECT]
    user_names = [s[CONF_NAME] for s in pump_config[CONF_SCHEDULES]]
    options = ["Off"] + user_names + [builtin_last_option]
    sel = await esphome_select.new_select(sel_conf, options=options)
    await cg.register_component(sel, sel_conf)
    cg.add(sel.set_pump_switch(pump_var))
