#pragma once
#include <string>

#include "esphome/components/litterbox/litterbox.h"
#include "esphome/components/mqtt/mqtt_client.h"
#include "esphome/core/component.h"

namespace esphome::litterbox {

class LitterboxMqtt : public Component {
 public:
  LitterboxMqtt(Litterbox *box, mqtt::MQTTClientComponent *client, const std::string &topic)
      : box_(box), client_(client), visit_topic_(topic + "/visit/last") {
    box->set_visit_sink([this](const char *data, size_t len) {
      return this->client_->publish(this->visit_topic_.c_str(), data, len, 0, true);
    });
  }
  void setup() override {
    this->client_->set_on_connect([this](bool) { this->box_->send_visits(); });
  }

 protected:
  Litterbox *box_;
  mqtt::MQTTClientComponent *client_;
  std::string visit_topic_;
};

}  // namespace esphome::litterbox
