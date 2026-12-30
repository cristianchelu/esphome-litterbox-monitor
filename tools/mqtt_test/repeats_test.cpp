// A command that comes twice: docs/modularity/MQTT.md calls it the hash against repeats.
#include "../../components/litterbox_mqtt/repeats.h"

#include "check.h"

using namespace esphome::litterbox;

static const std::string BOX = "settings/box_g/set", FULL = "settings/litter_full_kg/set";
static bool done(const Repeats &r, const std::string &topic, const std::string &payload) {
  return r.done(topic, payload.data(), payload.size());
}
static void remember(Repeats &r, const std::string &topic, const std::string &payload) {
  r.remember(topic, payload.data(), payload.size());
}

static void test_the_same_again() {
  Repeats r;
  SAME(done(r, BOX, "1690"), false);
  remember(r, BOX, "1690");
  SAME(done(r, BOX, "1690"), true);
  SAME(done(r, BOX, "1691"), false);
  SAME(done(r, FULL, "1690"), false);
}
static void test_asked_again_once_the_topic_was_emptied() {
  Repeats r;
  remember(r, BOX, "1690");
  remember(r, FULL, "4.6");
  r.emptied(BOX);
  SAME(done(r, BOX, "1690"), false);
  SAME(done(r, FULL, "4.6"), true);
}
static void test_waits_for_its_own_empty_message() {
  Repeats r;
  SAME(r.waiting(), false);
  remember(r, BOX, "1690");
  SAME(r.waiting(), true);
  r.emptied(FULL);
  SAME(r.waiting(), true);
  r.emptied(BOX);
  SAME(r.waiting(), false);
}
static void test_the_empty_message_was_missed() {
  // The connection dropped after the topic was emptied: nothing comes any more.
  Repeats r;
  remember(r, BOX, "1690");
  remember(r, FULL, "4.6");
  r.clear();
  SAME(r.waiting(), false);
  SAME(done(r, BOX, "1690"), false);
}
static void test_only_the_last_of_a_topic() {
  Repeats r;
  remember(r, BOX, "1690");
  remember(r, BOX, "1700");
  SAME(done(r, BOX, "1690"), false);
  SAME(done(r, BOX, "1700"), true);
  r.emptied(BOX);
  SAME(r.waiting(), false);
}
static void test_forgets_the_oldest_when_full() {
  Repeats r;
  for (size_t i = 0; i <= Repeats::ROOM; i++) remember(r, "cats/" + std::to_string(i) + "/set", "{}");
  SAME(done(r, "cats/0/set", "{}"), false);
  for (size_t i = 1; i <= Repeats::ROOM; i++) SAME(done(r, "cats/" + std::to_string(i) + "/set", "{}"), true);
}
static void test_a_place_freed_in_the_middle() {
  Repeats r;
  for (size_t i = 0; i < Repeats::ROOM; i++) remember(r, "cats/" + std::to_string(i) + "/set", "{}");
  r.emptied("cats/3/set");
  remember(r, BOX, "1690");
  SAME(done(r, "cats/0/set", "{}"), true);
  SAME(done(r, BOX, "1690"), true);
}
static void test_kept_in_flash() {
  // As Kept<T> does it: copied and compared as bytes, and all 0 at first.
  static_assert(std::is_trivially_copyable_v<Repeats>);
  Repeats r;
  remember(r, BOX, "1690");
  Repeats loaded;
  memcpy(&loaded, &r, sizeof(r));
  SAME(done(loaded, BOX, "1690"), true);
  loaded.emptied(BOX);
  const Repeats fresh;
  SAME(memcmp(&loaded, &fresh, sizeof(fresh)) == 0, true);
}

int main() {
  const Test tests[] = {T(the_same_again), T(asked_again_once_the_topic_was_emptied),
                        T(waits_for_its_own_empty_message), T(only_the_last_of_a_topic), T(the_empty_message_was_missed),
                        T(forgets_the_oldest_when_full), T(a_place_freed_in_the_middle), T(kept_in_flash)};
  return run_tests(tests);
}
