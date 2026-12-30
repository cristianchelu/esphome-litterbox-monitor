#pragma once
// When a cat was last in, across restarts. Something that happened before the
// clock was set gets its time later.
#include <cstdint>
#include <ctime>

namespace esphome::litterbox {

/** It happened, but the clock wasn't set yet. 0: it never did. */
static constexpr time_t UNDATED = -1;

struct LastVisit {
  time_t at{0};         // the end of the last visit the box saw
  time_t missed_to{0};  // until then a cat may have been in unseen
};

/** Gives `when` its time, once the clock is set. Without `ms` from this start, the start is the latest it can be. */
inline void date(time_t &when, uint32_t ms, uint32_t now_ms, time_t now) {
  if (when == UNDATED) when = now - (now_ms - ms) / 1000;
}

}  // namespace esphome::litterbox
