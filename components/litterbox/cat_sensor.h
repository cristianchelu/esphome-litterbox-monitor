#pragma once
// A sensor of one cat, named after it: "Luna Weight". ESPHome fixes its
// entities at compile time, so there is a set of these for every cat the box
// can know, and the ones without a cat stay hidden.
#include <string>

#include "esphome/components/sensor/sensor.h"

namespace esphome::litterbox {

class CatSensor : public sensor::Sensor {
 public:
  explicit CatSensor(const char *what) : what_(what) {}

  /** What it tells of a cat: "Weight". */
  const char *what() const { return this->what_; }

  /**
   * Take the cat's name, or hide without one. Clients ask for the entities
   * once, when they connect, so this is for before any can.
   */
  void belong_to(const char *cat) {
    this->flags_.internal = *cat == '\0';
    if (this->flags_.internal) return;
    this->own_name_ = std::string(cat) + " " + this->what_;
    this->name_ = StringRef(this->own_name_);
    this->calc_object_id_();
  }

  /**
   * The key clients tell sensors apart by comes from the name with every
   * letter outside a-z flattened, so Țuțu's and Șușu's are the same.
   */
  void next_key() { this->object_id_hash_++; }

 protected:
  const char *what_;
  std::string own_name_;
};

}  // namespace esphome::litterbox
