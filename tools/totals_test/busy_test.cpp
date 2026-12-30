// When the box can be left alone, and what it tells of its calibration.
#include "test_box.h"

#define IS(a, want) \
  do { \
    if ((a) != (want)) { \
      printf("  line %d: %s is %s\n", __LINE__, #a, (a) ? "true" : "false"); \
      failures++; \
    } \
  } while (0)

static bool broker_up = true;
static void with_a_journal() {
  fake_journal.assign(80 * VisitStore::SECTOR, 0xFF);
}

/** Zeroed and quiet. A new box takes its own weight for something on it. */
static void settle(Box &b, float g = LEVEL_G) {
  b.at(g, 10);
  b.box.reset_clean();
  b.box.set_cat_weight(0, CAT_G / 1000);
  b.at(g, 20);
}

static void test_quiet_box_is_not_busy() {
  Box b(ESP_RST_POWERON);
  settle(b);
  IS(b.box.is_busy(), false);
  IS(b.box.in_use(), false);
}
static void test_busy_until_it_has_looked() {
  Box b(ESP_RST_DEEPSLEEP);
  IS(b.box.is_busy(), true);
  b.at(LEVEL_G, 1);
  IS(b.box.is_busy(), true);
}
static void test_dead_scale_does_not_keep_it_busy() {
  Box b(ESP_RST_POWERON);
  b.silent(10);
  IS(b.box.is_busy(), false);
}
static void test_busy_for_a_whole_visit() {
  Box b(ESP_RST_POWERON);
  settle(b);
  b.at(LEVEL_G + CAT_G, 1, 15);
  IS(b.box.in_use(), true);
  b.at(LEVEL_G + CAT_G, 40, 15);
  IS(b.box.in_use(), true);
  b.at(LEVEL_G + 60, 2);
  IS(b.box.in_use(), true);
  b.at(LEVEL_G + 60, 20);
  IS(b.box.is_busy(), false);
}
/** The timeout closes the event under a cat that only breathes. */
static void test_busy_under_a_cat_that_lies_still() {
  Box b(ESP_RST_POWERON);
  settle(b);
  b.at(LEVEL_G + CAT_G, 5, 15);
  bool always = true;
  for (int i = 0; i < 180; i++) {
    b.at(LEVEL_G + CAT_G, 1, 3);
    always &= b.box.in_use();
  }
  IS(always, true);
}
/** No event opens on that: it saw no change. */
static void test_busy_when_it_starts_with_a_cat_in() {
  {
    Box b(ESP_RST_POWERON);
    settle(b);
    b.shut_down();
  }
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + CAT_G, 30);
  IS(b.box.is_busy(), true);
}
static void test_busy_while_calibrating() {
  Box b(ESP_RST_POWERON);
  settle(b, 5000);
  b.at(5100, 0.5);
  b.at(5000, 0.5);
  b.box.calibrate_tare();  // takes 5 s
  IS(b.box.calibration_tared(), false);
  IS(b.box.in_use(), true);
  b.at(5000, 60, 1);  // tared: the known weight is next
  IS(b.box.calibration_tared(), true);
  IS(b.box.in_use(), true);
  b.at(7000, 10);
  b.box.calibrate_weight(1.0f);
  b.at(7000, 60, 1);
  IS(b.box.is_busy(), false);
}
static void test_busy_until_a_new_cat_is_in() {
  Box b(ESP_RST_POWERON);
  settle(b);
  b.box.add_cat("Milo", 5);
  IS(b.box.in_use(), true);
#ifdef USE_API
  b.at(LEVEL_G, 2);  // the restart that shows it is still to come
  IS(b.box.in_use(), true);
#else
  b.at(LEVEL_G, 2);
  IS(b.box.is_busy(), false);
#endif
}
static void test_busy_until_the_visit_is_sent() {
  with_a_journal();
  Box b(ESP_RST_POWERON, [](const char *, size_t) { return broker_up; });
  settle(b);
  IS(b.box.is_busy(), false);
  b.visit(LEVEL_G, 60);
  NEAR(b.box.unsent_visits(), 1, 0);
  IS(b.box.is_busy(), true);
  IS(b.box.in_use(), false);

  broker_up = false;
  run_task_once();
  NEAR(b.box.unsent_visits(), 1, 0);
  IS(b.box.is_busy(), true);

  broker_up = true;
  run_task_once();
  NEAR(b.box.unsent_visits(), 0, 0);
  IS(b.box.is_busy(), false);
}
static void test_visit_unsent_before_a_restart_keeps_it_busy() {
  with_a_journal();
  auto sink = [](const char *, size_t) { return broker_up; };
  {
    Box b(ESP_RST_POWERON, sink);
    settle(b);
    b.visit(LEVEL_G, 60);
    b.shut_down();
  }
  Box b(ESP_RST_DEEPSLEEP, sink);
  b.at(LEVEL_G + 60, 10);
  NEAR(b.box.unsent_visits(), 1, 0);
  IS(b.box.is_busy(), true);
}

static void test_no_calibration_yet() {
  Box b(ESP_RST_POWERON);
  const Calibration c = b.box.calibration();
  IS(c.valid(), false);
  NEAR(c.counts_per_kg, 1, 0);
  NEAR(c.at, 0, 0);
}
static void test_calibration_can_be_read() {
  {
    Box b(ESP_RST_POWERON);
    settle(b, 5000);
    b.box.calibrate_tare();
    b.at(5000, 10, 1);
    IS(b.box.calibration().valid(), false);  // not before the second step
    b.at(7000, 10);
    b.box.calibrate_weight(1.0f);
    b.at(7000, 4.9, 1);
    const time_t before = b.clock.now().timestamp;
    b.at(7000, 0.1, 1);
    const Calibration c = b.box.calibration();
    IS(c.valid(), true);
    NEAR(c.zero_counts, 5, 0.001);
    NEAR(c.counts_per_kg, 2, 0.001);
    NEAR(c.at, before, 1);
    b.shut_down();
  }
  Box b(ESP_RST_DEEPSLEEP);
  NEAR(b.box.calibration().zero_counts, 5, 0.001);
  NEAR(b.box.calibration().counts_per_kg, 2, 0.001);
}
static void test_a_silent_scale_calibrates_nothing() {
  Box b(ESP_RST_POWERON);
  b.silent(5);
  b.box.calibrate_tare();
  b.silent(20);
  IS(b.box.calibration_tared(), false);
  b.box.calibrate_weight(1.0f);
  IS(b.box.calibration().valid(), false);
  NEAR(b.box.calibration().counts_per_kg, 1, 0);
}
/** The known weight wasn't put on. */
static void test_the_same_reading_twice_calibrates_nothing() {
  Box b(ESP_RST_POWERON);
  settle(b, 5000);
  b.box.calibrate_tare();
  b.at(5000, 6);
  b.box.calibrate_weight(1.0f);
  b.at(5000, 20);
  IS(b.box.calibration().valid(), false);
  NEAR(b.box.calibration().counts_per_kg, 1, 0);
}
/** No two readings of a real scale are the same. */
static void test_noise_alone_calibrates_nothing() {
  for (float moved : {0.5f, -0.5f, 3.0f}) {
    Box b(ESP_RST_POWERON);
    settle(b, 5000);
    b.box.calibrate_tare();
    b.at(5000, 6, 1);
    b.box.calibrate_weight(1.0f);
    b.at(5000 + moved, 20, 1);
    IS(b.box.calibration().valid(), false);
    NEAR(b.box.calibration().counts_per_kg, 1, 0);
  }
}
/** Counts as they come from the chip, too many to be a weight yet, and a light known weight. */
static void test_a_new_scale_calibrates() {
  Box b(ESP_RST_POWERON);
  constexpr float G = 1000 * 100;  // 100 counts a gram
  b.at(3e8f, 10, 2 * G);
  b.box.calibrate_tare();
  b.at(3e8f, 6, 2 * G);
  b.box.calibrate_weight(0.2f);
  b.at(3e8f + 200 * G, 20, 2 * G);
  IS(b.box.calibration().valid(), true);
  NEAR(b.box.calibration().counts_per_kg, 100000, 3000);
}
/** An older build could keep one like that. */
static void test_a_kept_calibration_that_is_no_number_is_not_valid() {
  for (float bad : {NAN, INFINITY, 0.0f}) IS((Calibration{5, bad, 0}).valid(), false);
  IS((Calibration{NAN, 2, 0}).valid(), false);
  IS((Calibration{5, 2, 0}).valid(), true);
}

int main() {
  const Test tests[] = {
      T(quiet_box_is_not_busy), T(busy_until_it_has_looked), T(dead_scale_does_not_keep_it_busy),
      T(busy_for_a_whole_visit), T(busy_under_a_cat_that_lies_still), T(busy_when_it_starts_with_a_cat_in),
      T(busy_while_calibrating), T(busy_until_a_new_cat_is_in), T(busy_until_the_visit_is_sent),
      T(visit_unsent_before_a_restart_keeps_it_busy), T(no_calibration_yet), T(calibration_can_be_read),
      T(a_silent_scale_calibrates_nothing), T(the_same_reading_twice_calibrates_nothing), T(noise_alone_calibrates_nothing),
      T(a_new_scale_calibrates),
      T(a_kept_calibration_that_is_no_number_is_not_valid),
  };
  return run_tests(tests);
}
