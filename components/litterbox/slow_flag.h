#pragma once
// A yes/no that takes its time to change: an ESPHome binary sensor with a
// delayed_on or delayed_off filter, without needing the sensor.
#include <cstdint>

namespace esphome::litterbox {

enum class Edge : uint8_t { NONE, ON, OFF };

class SlowFlag {
 public:
  void set_delays(uint32_t on_ms, uint32_t off_ms) {
    this->on_ms_ = on_ms;
    this->off_ms_ = off_ms;
  }

  /** What it is now. Answers with the change, if that is at once. */
  Edge set(bool now_on, uint32_t now_ms) {
    if (this->heard_ && now_on == this->input_) return Edge::NONE;
    this->heard_ = true;
    this->input_ = now_on;
    this->since_ms_ = now_ms;
    this->waiting_ = true;
    return this->delay_() == 0 ? this->settle_() : Edge::NONE;
  }

  /** Time has passed. Answers with the change, if it took effect. */
  Edge poll(uint32_t now_ms) {
    if (!this->waiting_ || now_ms - this->since_ms_ < this->delay_()) return Edge::NONE;
    return this->settle_();
  }

  bool on() const { return this->on_; }
  bool known() const { return this->known_; }

 private:
  uint32_t delay_() const { return this->input_ ? this->on_ms_ : this->off_ms_; }
  Edge settle_() {
    this->waiting_ = false;
    const bool first = !this->known_;
    if (!first && this->on_ == this->input_) return Edge::NONE;
    this->known_ = true;
    this->on_ = this->input_;
    // Learning how things are at boot is no change.
    if (first) return Edge::NONE;
    return this->on_ ? Edge::ON : Edge::OFF;
  }

  uint32_t on_ms_{0}, off_ms_{0}, since_ms_{0};
  bool heard_{false}, input_{false}, waiting_{false}, known_{false}, on_{false};
};

}  // namespace esphome::litterbox
