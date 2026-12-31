# Bed Sensor
## Overview
The Bed Sensor component detects occupancy for each side of a bed using resistive pressure sensors connected to an ADC input. It alternates power between two sides using binary outputs, reads the ADC value after each switch, and publishes per-side occupancy, a combined "someone in bed" sensor, an occupancy count, and a status text sensor.

## Hardware Setup
Each side of the bed needs a resistive pressure sensor wired between a GPIO output pin and a shared analog input pin. The component drives each side's output high in turn, reads the ADC value, then drives it low before switching to the other side.

## Example YAML Configuration
```yaml
output:
  - platform: gpio
    id: bed_side_one_output
    pin: GPIO16

  - platform: gpio
    id: bed_side_two_output
    pin: GPIO17

sensor:
  - platform: adc
    id: bed_adc
    pin: A0
    raw: true
    update_interval: never

  - platform: bed_sensor
    side_one_value:
      name: "Bed Side One Value"
    side_two_value:
      name: "Bed Side Two Value"
    count:
      name: "Bed Occupancy Count"

bed_sensor:
  adc_sensor: bed_adc
  update_interval: 2s
  vacant_readings: 3
  side_one:
    status_name: "Person One"
    output: bed_side_one_output
  side_two:
    status_name: "Person Two"
    output: bed_side_two_output

binary_sensor:
  - platform: bed_sensor
    side_one:
      name: "Bed Side One Occupied"
    side_two:
      name: "Bed Side Two Occupied"
    someone:
      name: "Someone In Bed"

text_sensor:
  - platform: bed_sensor
    status:
      name: "Bed Status"
```

## Configuration Variables
The `bed_sensor` component holds the hardware and naming configuration. Only one `bed_sensor` is allowed per device. Its entities are configured under the `binary_sensor`, `sensor` and `text_sensor` platforms, and each of them is optional.

### `bed_sensor` Component
* **id** (Optional, id): Manually specify the component ID used for code generation and by the platforms below.
* **adc_sensor** (Required, id): The ID of an ADC sensor used to read the pressure values. The ADC sensor should have `update_interval: never` so that the bed sensor controls when it is read and `raw: true` to get the raw values instead of the voltage.
* **update_interval** (Optional, Time, default: `2s`): How often the bed sensor alternates sides and updates occupancy state.
* **side_one** (Required): Configuration for side one of the bed.
  * **status_name** (Required, string): The name used in the status text sensor for this side (e.g. "Alice").
  * **output** (Required, id): The ID of a binary output used to power the pressure sensor on this side.
* **side_two** (Required): Configuration for side two of the bed. Same options as `side_one`.
* **someone_status_name** (Optional, string, default: `Someone`): The name used in the status text sensor when someone is in the middle of the bed.
* **vacant_readings** (Optional, int, 1-10, default: `1`): How many readings in a row have to be vacant before a side is reported as vacant. Raise it to ignore brief dropouts, for example when someone rolls over. Becoming occupied is never delayed. It applies to every occupancy entity (the binary sensors, `count` and `status`), but not to the raw side values. Each side is read every second `update_interval`, so with the default interval `3` ignores dropouts of up to two readings (about 8 seconds) and reports a real exit about 8 seconds later than `1` does.

### `binary_sensor` Platform
All support the standard binary sensor options and default to `device_class: occupancy` and `icon: mdi:bed`.
* **bed_sensor_id** (Optional, id): The ID of the `bed_sensor` component. Defaults to the one on the device, so it is normally left out.
* **side_one** (Optional): `true` when side one is occupied.
* **side_two** (Optional): `true` when side two is occupied.
* **someone** (Optional): `true` when someone is in the bed but in the middle, not on one side or the other.

### `sensor` Platform
All support the standard sensor options.
* **bed_sensor_id** (Optional, id): The ID of the `bed_sensor` component. Defaults to the one on the device, so it is normally left out.
* **side_one_value** (Optional): The raw ADC value for side one. Defaults to `icon: mdi:numeric`, `accuracy_decimals: 0`, and `entity_category: diagnostic`.
* **side_two_value** (Optional): The raw ADC value for side two. Same defaults as `side_one_value`.
* **count** (Optional): The total number of occupants detected (0–2). Defaults to `icon: mdi:counter` and `accuracy_decimals: 0`.

### `text_sensor` Platform
* **bed_sensor_id** (Optional, id): The ID of the `bed_sensor` component. Defaults to the one on the device, so it is normally left out.
* **status** (Optional): A human-readable occupancy status (e.g. "Empty", "Alice", "Alice and Bob"). Supports the standard text sensor options and defaults to `icon: mdi:bed`.
