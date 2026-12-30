#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "esphome/components/litterbox/litterbox.h"
#include "esphome/components/mqtt/mqtt_client.h"
#include "esphome/core/component.h"

#include "commands.h"
#include "messages.h"
#include "repeats.h"

namespace esphome::litterbox {

/** The MQTT side of the box, as in docs/MQTT.md. */
class LitterboxMqtt : public Component {
 public:
  LitterboxMqtt(Litterbox *box, mqtt::MQTTClientComponent *client, const std::string &topic);
  /** Of the MQTT client. */
  void set_keepalive(uint32_t seconds) { this->keepalive_ms_ = seconds * 1000; }
  void setup() override;
  void loop() override;

  /**
   * Whether sleeping or restarting now would cut a command short. One that waits
   * for a cat to leave or for the clock doesn't count: it is safe on the broker.
   * Nor does one that is done, while the broker is away: that is in flash.
   */
  bool is_busy() const;

 protected:
  enum class Step : uint8_t {
    JUDGE,      // not begun
    CALIBRATE,  // the scale is being read
    SAVE,       // the box still has to change its cats
    EMPTY,      // done or refused; the topic is still to be emptied
    ANSWER,     // `result` is still to be sent
  };
  struct Task {
    std::string topic, payload;  // without the root; no more than COMMAND_LEN of it
    Command command;
    Step step{Step::JUDGE};
    const char *error{""};  // why it failed
    bool waits{false};      // it was judged, and has to wait
    bool answered{false};   // a repeat, which gets no second `result`
  };

  void on_connect_();
  void on_message_(std::string_view topic, std::string_view payload);
  void on_empty_(std::string_view topic);
  /** True once it is finished. */
  bool work_(Task &task);
  void judge_(Task &task);
  void begin_(Task &task);
  void finish_(Task &task, const char *error);
  void send_stats_();
  void send_live_();
  bool publish_(const std::string &topic, const char *data, size_t len, bool retain);

  Litterbox *box_;
  mqtt::MQTTClientComponent *client_;
  std::string root_, visit_topic_;  // the root with its "/"

  std::vector<Task> tasks_;  // in the order they came
  Kept<Repeats> repeats_{0x0ca75101};
  uint32_t repeats_ms_{0};  // when a topic was last emptied, or the connection made
  std::vector<std::string> emptied_;  // by the box, on this connection; the broker sends each back
  uint32_t keepalive_ms_{15000};

  char fw_[9]{};
  char buf_[STATS_LEN];
  bool stats_sent_{false};  // since connecting
  uint32_t stats_ms_{0}, looked_ms_{0}, live_ms_{0};
  uint32_t fingerprint_{0};
};

}  // namespace esphome::litterbox
