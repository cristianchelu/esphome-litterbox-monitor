#pragma once
// Waste, visits and litter across a restart. Going by the weight alone, a power
// cut can hide a scoop, a visit or a top-up, so they come back only if the box
// weighs what it did.
#include <esp_system.h>

#include <cmath>

namespace esphome::litterbox {

struct Totals {
  float waste_g{NAN}, visits{NAN}, litter_kg{NAN};
  // The power was cut and the box hasn't been weighed since. In flash, so that
  // another restart in between doesn't skip that.
  int in_doubt{0};
};

/** Back within seconds, or asleep until something moved: nothing went unseen. */
inline bool came_straight_back(esp_reset_reason_t why) {
  switch (why) {
    case ESP_RST_SW:
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
    case ESP_RST_CPU_LOCKUP:
    case ESP_RST_DEEPSLEEP:
      return true;
    default:
      return false;
  }
}

}  // namespace esphome::litterbox
