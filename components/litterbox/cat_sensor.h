#pragma once
// A sensor of one cat, named after it: "Luna Weight". ESPHome fixes its
// entities at compile time, so there is a set of these for every cat the box
// can know, and the ones without a cat stay hidden.
#include <string>

#include "esphome/components/sensor/sensor.h"
#include "esphome/core/helpers.h"
#include "esphome/core/version.h"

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
    this->name_ = ProgmemStringRef(StringRef(this->own_name_));
    // The key clients tell sensors apart by.
    const uint32_t key = fnv1_hash(this->own_name_);
#if ESPHOME_VERSION_CODE >= VERSION_CODE(2026, 12, 0)
    this->entity_key_ = key;
#else
    this->object_id_hash_ = key;
#endif
  }

 protected:
  const char *what_;
  std::string own_name_;
};

}  // namespace esphome::litterbox
