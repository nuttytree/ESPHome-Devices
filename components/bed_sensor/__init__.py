import esphome.codegen as cg
from esphome.components import output
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_OUTPUT
from esphome.types import ConfigType

CODEOWNERS = ["@nuttytree"]
DOMAIN = "bed_sensor"

adc_ns = cg.esphome_ns.namespace("adc")
ADCSensor = adc_ns.class_("ADCSensor")

bed_sensor_ns = cg.esphome_ns.namespace("bed_sensor")
BedSensor = bed_sensor_ns.class_("BedSensor", cg.PollingComponent)

CONF_ADC_SENSOR = "adc_sensor"
CONF_BED_SENSOR_ID = "bed_sensor_id"
CONF_SIDE_ONE = "side_one"
CONF_SIDE_TWO = "side_two"
CONF_SOMEONE_STATUS_NAME = "someone_status_name"
CONF_STATUS_NAME = "status_name"

ICON_BED = "mdi:bed"

BED_SIDE_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_STATUS_NAME): cv.string,
        cv.Required(CONF_OUTPUT): cv.use_id(output.BinaryOutput),
    }
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(BedSensor),
        cv.Required(CONF_ADC_SENSOR): cv.use_id(ADCSensor),
        cv.Required(CONF_SIDE_ONE): BED_SIDE_SCHEMA,
        cv.Required(CONF_SIDE_TWO): BED_SIDE_SCHEMA,
        cv.Optional(CONF_SOMEONE_STATUS_NAME, default="Someone"): cv.string,
    }
).extend(cv.polling_component_schema("2s"))

# Extended by the entity platforms to find the hub their entities belong to
BED_SENSOR_CHILD_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_BED_SENSOR_ID): cv.use_id(BedSensor),
    }
)


async def to_code(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    await cg.add_variable(var.set_adc_sensor, config[CONF_ADC_SENSOR])

    side_one = config[CONF_SIDE_ONE]
    cg.add(var.set_side_one_name(side_one[CONF_STATUS_NAME]))
    await cg.add_variable(var.set_side_one_output, side_one[CONF_OUTPUT])

    side_two = config[CONF_SIDE_TWO]
    cg.add(var.set_side_two_name(side_two[CONF_STATUS_NAME]))
    await cg.add_variable(var.set_side_two_output, side_two[CONF_OUTPUT])

    cg.add(var.set_someone_name(config[CONF_SOMEONE_STATUS_NAME]))
    # Built here rather than at runtime, so the status text sensor publishes a string
    # literal instead of concatenating one on the heap.
    cg.add(
        var.set_combined_name(
            f"{side_one[CONF_STATUS_NAME]} and {side_two[CONF_STATUS_NAME]}"
        )
    )
