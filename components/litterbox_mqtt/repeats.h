#pragma once
// Keeps a command from being carried out twice. Its topic is emptied once it is
// done, but if the connection drops before that, the broker sends it again, and
// an old value would undo a newer one set on the box.
//
// So the box remembers what it has done until the broker sends back the empty
// message, as it does to whoever is subscribed. In this order: do it,
// remember(), save, empty the topic. Free of ESPHome (tools/mqtt_test).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string_view>
#include <type_traits>

namespace esphome::litterbox {

/** Kept in flash as it is. */
class Repeats {
 public:
  static constexpr size_t ROOM = 8;

  /** Has it been done, with its topic still to be emptied? Then only empty it, again. */
  bool done(std::string_view topic, const char *payload, size_t len) const {
    const Entry *entry = this->find_(topic);
    return entry != std::end(this->entries_) && entry->command == hash_({payload, len}, hash_(topic));
  }
  /** Replaces the one before on this topic. When full, the oldest goes. */
  void remember(std::string_view topic, const char *payload, size_t len) {
    this->emptied(topic);
    if (this->entries_[ROOM - 1].topic != 0) this->drop_(this->entries_);
    Entry *free = std::find_if(this->entries_, std::end(this->entries_), [](const Entry &e) { return e.topic == 0; });
    *free = {hash_(topic), hash_({payload, len}, hash_(topic))};
  }
  /** Whether the empty message of this topic is still to come. */
  bool expects(std::string_view topic) const { return this->find_(topic) != std::end(this->entries_); }
  /** An empty message came in: the broker has let go of the command. */
  void emptied(std::string_view topic) {
    const Entry *entry = this->find_(topic);
    if (entry != std::end(this->entries_)) this->drop_(this->entries_ + (entry - this->entries_));
  }
  /**
   * Whether an empty message is still to come. A box that sleeps without it
   * would take the same command, given anew, for a repeat.
   */
  bool waiting() const { return this->entries_[0].topic != 0; }

  /**
   * For some seconds after connecting, once what the broker kept has come. What
   * didn't come again was emptied before, and its empty message missed: without
   * this the box would wait for it for ever.
   */
  void clear() { *this = {}; }

 private:
  struct Entry {
    uint32_t topic, command;  // hashes; topic 0 = free
  };
  /** FNV-1a, never 0. */
  static uint32_t hash_(std::string_view text, uint32_t hash = 2166136261u) {
    for (const char c : text) hash = (hash ^ (uint8_t) c) * 16777619u;
    return hash ? hash : 1;
  }
  const Entry *find_(std::string_view topic) const {
    return std::find_if(this->entries_, std::end(this->entries_),
                        [hash = hash_(topic)](const Entry &e) { return e.topic == hash; });
  }
  void drop_(Entry *entry) {
    std::move(entry + 1, std::end(this->entries_), entry);
    this->entries_[ROOM - 1] = {};
  }

  Entry entries_[ROOM]{};  // oldest first, the free ones last
};
static_assert(std::is_trivially_copyable_v<Repeats>);

}  // namespace esphome::litterbox
