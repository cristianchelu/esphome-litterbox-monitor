// The daily counts, around a start without a clock and a visit that the timeout splits in two.
#include "test_box.h"

/** Visits, pees and poops of Luna today, as shown. */
#define DAILY(b, v, pee, poop) \
  do { \
    NEAR((b).cats[1]->state, v, 0); \
    NEAR((b).cats[2]->state, pee, 0); \
    NEAR((b).cats[3]->state, poop, 0); \
  } while (0)

static void set_clock(Box &b, int day) {
  fake_clock_set = true;
  fake_day = day;
  b.clock.on_sync();
}

/** A box that is tared and knows what Luna weighs. */
static void start(Box &b) {
  b.at(LEVEL_G, 20);
  b.box.reset_clean();
  b.box.set_cat_weight(0, CAT_G / 1000);
  b.at(LEVEL_G, 20);
}
/** Luna, squatting for 20 s and leaving 60 g. */
static void squat(Box &b) {
  b.at(LEVEL_G + 2500, 0.3);
  b.at(LEVEL_G + CAT_G, 15, 60);
  b.at(LEVEL_G + CAT_G, 20, 1);
  b.at(LEVEL_G + CAT_G + 60, 10, 60);
  b.at(LEVEL_G + 2500, 0.3);
  b.at(LEVEL_G + 60, 20);
}

/** One visit on day 360, then off, and back on without a clock. */
static void night_without_clock() {
  {
    Box b(ESP_RST_POWERON);
    start(b);
    squat(b);
    DAILY(b, 1, 1, 0);
    b.shut_down();
  }
  power_cut();
  fake_clock_set = false;
}

static void test_visit_before_the_clock_counts_for_the_new_day() {
  night_without_clock();
  Box b(ESP_RST_POWERON);
  start(b);
  squat(b);
  DAILY(b, 2, 2, 0);
  set_clock(b, 361);
  DAILY(b, 1, 1, 0);
  // Only once: the day after starts at zero.
  set_clock(b, 362);
  DAILY(b, 0, 0, 0);
}

static void test_visit_before_the_clock_on_the_same_day() {
  night_without_clock();
  Box b(ESP_RST_POWERON);
  start(b);
  squat(b);
  set_clock(b, 360);
  DAILY(b, 2, 2, 0);
  // That visit is day 360's: it doesn't come along to the next.
  set_clock(b, 361);
  DAILY(b, 0, 0, 0);
}

static void test_no_visit_before_the_clock() {
  night_without_clock();
  Box b(ESP_RST_POWERON);
  start(b);
  set_clock(b, 361);
  DAILY(b, 0, 0, 0);
}

static void test_another_cat_before_the_clock() {
  night_without_clock();
  try {
    Box b(ESP_RST_POWERON);
    start(b);
    squat(b);
    b.box.remove_cat("Luna");
    b.box.add_cat("Milo", 5);
    b.at(LEVEL_G + 60, 1);
    set_clock(b, 361);
    DAILY(b, 0, 0, 0);
    b.at(LEVEL_G + 60, 20);
  } catch (Restart &) {  // with USE_API, to show the new cat
  }
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 60, 20);
  DAILY(b, 0, 0, 0);
}

/** The timeout ends the event under a cat that only breathes; it leaves in the next one. */
static void split(Box &b, float first_g, void (*second)(Box &)) {
  start(b);
  b.at(LEVEL_G + first_g, 5, 60);
  b.at(LEVEL_G + first_g, 150, 3);
  NEAR(b.other[3].state, 129, 3);  // its duration: the first half is over
  second(b);
  b.at(LEVEL_G + 60, 20);
}

static void test_recognised_only_in_the_second_half() {
  Box b(ESP_RST_POWERON);
  split(b, 3000, squat);
  DAILY(b, 1, 1, 0);
}

static void test_recognised_in_both_halves() {
  Box b(ESP_RST_POWERON);
  split(b, CAT_G, squat);
  NEAR(b.cats[1]->state, 1, 0);
}

static void test_recognised_in_neither_half() {
  Box b(ESP_RST_POWERON);
  split(b, 3000, [](Box &box) { box.at(LEVEL_G + 3000, 15, 60); });
  DAILY(b, 0, 0, 0);
}

static void test_the_visit_after_a_split_one() {
  Box b(ESP_RST_POWERON);
  split(b, CAT_G, squat);
  squat(b);
  NEAR(b.cats[1]->state, 2, 0);
}

int main() {
  const Test tests[] = {
      T(visit_before_the_clock_counts_for_the_new_day),
      T(visit_before_the_clock_on_the_same_day),
      T(no_visit_before_the_clock),
      T(another_cat_before_the_clock),
      T(recognised_only_in_the_second_half),
      T(recognised_in_both_halves),
      T(recognised_in_neither_half),
      T(the_visit_after_a_split_one),
  };
  return run_tests(tests);
}
