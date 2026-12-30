// When a cat was last in, for telling whether a scoop reported late came after it.
#include "test_box.h"

static constexpr uint32_t KEY = 1944399030U ^ 0x0ca75004;

static time_t now() { return 1798000000 + fake_ms / 1000; }
static void set_clock(Box &b) {
  fake_clock_set = true;
  b.clock.on_sync();
}

/** A scooped box, then a visit that left 60 g. Tells when it ended. */
static time_t one_visit(Box &b) {
  b.at(LEVEL_G, 20);
  b.box.reset_clean();
  b.box.set_cat_weight(0, CAT_G / 1000);
  b.at(LEVEL_G, 20);
  b.visit(LEVEL_G, 60);
  const time_t ended = now() - 12;  // of the 20 s, 4 without movement and 4 without activity
  b.at(LEVEL_G + 60, 60);
  return ended;
}
static time_t one_visit_then(void (*what)()) {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  b.shut_down();
  what();
  return ended;
}
static void nothing() {}

static void test_none_yet() {
  Box b(ESP_RST_POWERON);
  const time_t start = now();
  b.at(LEVEL_G, 30);
  NEAR(b.box.last_visit(), 0, 0);
  NEAR(b.box.cat_in_since(start + 20), false, 0);
}
static void test_when_it_ended() {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  NEAR(b.box.last_visit(), ended, 2);
  NEAR(b.box.cat_in_since(ended - 30), true, 0);
  NEAR(b.box.cat_in_since(b.box.last_visit()), true, 0);
  NEAR(b.box.cat_in_since(ended + 30), false, 0);
}
static void test_a_scoop_is_no_visit() {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  for (int i = 0; i < 20; i++) b.at(LEVEL_G + 160, 1), b.at(LEVEL_G - 50, 1);
  b.at(LEVEL_G - 100, 30);
  NEAR(b.waste.state, 0, 0);
  NEAR(b.box.last_visit(), ended, 2);
}
/** The timeout closes the event under a cat that only breathes. */
static void test_when_a_still_cat_left() {
  Box b(ESP_RST_POWERON);
  one_visit(b);
  b.at(LEVEL_G + CAT_G, 5, 15);
  b.at(LEVEL_G + CAT_G, 150, 3);
  b.at(LEVEL_G + 100, 60);
  NEAR(b.box.last_visit(), now() - 52, 2);
}

static void kept_after(esp_reset_reason_t why) {
  const time_t ended = one_visit_then(nothing);
  Box b(why);
  NEAR(b.box.last_visit(), ended, 2);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.last_visit(), ended, 2);
  NEAR(b.box.cat_in_since(ended - 30), true, 0);
  NEAR(b.box.cat_in_since(ended + 30), false, 0);
}
static void test_kept_after_an_update() { kept_after(ESP_RST_SW); }
static void test_kept_after_deep_sleep() { kept_after(ESP_RST_DEEPSLEEP); }

static void an_hour_without_power() {
  power_cut();
  fake_ms += 3600 * 1000;
}
static void test_power_cut_same_weight() {
  const time_t ended = one_visit_then(an_hour_without_power);
  Box b(ESP_RST_POWERON);
  NEAR(b.box.cat_in_since(ended + 1800), true, 0);  // not weighed yet
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.cat_in_since(ended + 1800), false, 0);
  NEAR(b.box.last_visit(), ended, 2);
}
static void test_power_cut_other_weight() {
  const time_t ended = one_visit_then(an_hour_without_power);
  {
    Box b(ESP_RST_POWERON);
    b.at(LEVEL_G + 110, 60);
    NEAR(b.box.cat_in_since(ended + 1800), true, 0);
    NEAR(b.box.cat_in_since(now() - 20), false, 0);
    NEAR(b.box.last_visit(), ended, 2);  // the last one it saw
    b.shut_down();
  }
  Box b(ESP_RST_DEEPSLEEP);
  NEAR(b.box.cat_in_since(ended + 1800), true, 0);
}

static void test_dated_once_the_clock_is_set() {
  fake_clock_set = false;
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  NEAR(b.box.last_visit(), 0, 0);
  NEAR(b.box.cat_in_since(now() + 1000), true, 0);
  set_clock(b);
  NEAR(b.box.last_visit(), ended, 2);
  NEAR(b.box.cat_in_since(ended + 30), false, 0);
}
static void test_undated_before_a_restart() {
  fake_clock_set = false;
  const time_t ended = one_visit_then(nothing);
  Box b(ESP_RST_SW);
  const time_t start = now();
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.cat_in_since(ended - 30), true, 0);
  set_clock(b);
  NEAR(b.box.last_visit(), start, 2);  // it can't have been later
  NEAR(b.box.cat_in_since(start + 10), false, 0);
}
/** The clock was set before, so nothing else is undated. */
static void test_undated_visit_counts_as_since() {
  one_visit_then(nothing);
  fake_clock_set = false;
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.cat_in_since(now()), false, 0);
  b.visit(LEVEL_G + 60, 30);
  NEAR(b.box.cat_in_since(now()), true, 0);
}
static void test_undated_power_cut_counts_as_since() {
  one_visit_then(an_hour_without_power);
  fake_clock_set = false;
  Box b(ESP_RST_POWERON);
  b.at(LEVEL_G + 110, 60);
  NEAR(b.box.cat_in_since(now()), true, 0);
  set_clock(b);
  NEAR(b.box.cat_in_since(now() - 20), false, 0);
}
/** The first start with a build that keeps it. */
static void test_visits_of_an_older_build() {
  const time_t ended = one_visit_then([] { fake_flash.written.erase(KEY); });
  Box b(ESP_RST_SW);
  NEAR(b.waste.state, 60, 3);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.last_visit(), 0, 0);
  NEAR(b.box.cat_in_since(ended - 30), true, 0);
  NEAR(b.box.cat_in_since(now() - 10), false, 0);
}
static void test_no_flash_writes_at_rest() {
  one_visit_then(nothing);
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 60, 10);
  const auto before = fake_flash.written[KEY];
  NEAR(before.empty(), false, 0);
  b.at(LEVEL_G + 61, 120);
  NEAR(fake_flash.written[KEY] == before, true, 0);
}

int main() {
  const Test tests[] = {
      T(none_yet), T(when_it_ended), T(a_scoop_is_no_visit), T(when_a_still_cat_left), T(kept_after_an_update),
      T(kept_after_deep_sleep), T(power_cut_same_weight), T(power_cut_other_weight),
      T(dated_once_the_clock_is_set), T(undated_before_a_restart),
      T(undated_visit_counts_as_since), T(undated_power_cut_counts_as_since), T(visits_of_an_older_build),
      T(no_flash_writes_at_rest),
  };
  return run_tests(tests);
}
