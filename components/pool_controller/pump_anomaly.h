#pragma once

#include "pump_switch.h"

#include "esphome/core/component.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text_sensor/text_sensor.h"

namespace esphome::pool_controller {

class PumpAnomalySwitch : public switch_::Switch, public Component {
 public:
  void setup() override;
  void write_state(bool state) override;
  void set_pump(PumpSwitch *pump) { this->pump_ = pump; }

 protected:
  PumpSwitch *pump_{nullptr};
};

class PumpAnomalyStatusBinarySensor : public binary_sensor::BinarySensor, public Component {
 public:
  void setup() override;
  void set_pump(PumpSwitch *pump) { this->pump_ = pump; }

 protected:
  PumpSwitch *pump_{nullptr};
};

/// Publishes the reason string of the most recent anomaly (see PumpSwitch::add_on_anomaly_callback),
/// so a single anomaly_status_binary_sensor `on` state can be disambiguated in the UI/history.
/// PumpSwitch pushes the reason into this sensor directly via set_anomaly_reason_sensor();
/// unlike the other anomaly entities it has no need to reach back to the pump.
class PumpAnomalyReasonTextSensor : public text_sensor::TextSensor, public Component {
 public:
  void setup() override;
};

}  // namespace esphome::pool_controller
