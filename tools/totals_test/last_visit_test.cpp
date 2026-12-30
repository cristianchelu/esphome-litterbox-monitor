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
  b.at(LEVEL_G, 30);
  NEAR(b.box.last_visit(), 0, 0);
  NEAR(b.box.cat_in_since(now() - 10), true, 0);  // its own weight could be a cat
  b.box.reset_clean();
  b.at(LEVEL_G, 30);
  NEAR(b.box.last_visit(), 0, 0);
  NEAR(b.box.cat_in_since(now() - 10), false, 0);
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

// ---- Something going on as it starts, which opens no event ----

static void test_not_sure_until_it_is_weighed() {
  const time_t ended = one_visit_then(nothing);
  Box b(ESP_RST_SW);
  NEAR(b.box.cat_in_since(ended + 30), true, 0);
  b.silent(20);
  NEAR(b.box.cat_in_since(ended + 30), true, 0);
}
static void in_as_it_starts(esp_reset_reason_t why, float left) {
  const time_t ended = one_visit_then(nothing);
  Box b(why);
  b.at(LEVEL_G + 60 + CAT_G, 20, 15);
  const time_t still_in = now();
  b.at(LEVEL_G + 60 + left, 30);
  NEAR(b.box.in_use(), false, 0);
  NEAR(b.box.cat_in_since(still_in), true, 0);
  NEAR(b.box.cat_in_since(ended + 30), true, 0);
  b.at(LEVEL_G + 60 + left, 60);
  NEAR(b.box.cat_in_since(now() - 30), false, 0);
  NEAR(b.box.last_visit(), ended, 2);  // the last one it saw
}
static void test_in_during_an_update() { in_as_it_starts(ESP_RST_SW, 40); }
static void test_the_cat_woke_it() { in_as_it_starts(ESP_RST_DEEPSLEEP, 40); }
static void test_the_cat_woke_it_and_left_little() { in_as_it_starts(ESP_RST_DEEPSLEEP, 5); }
static void test_came_and_went_during_an_update() {
  const time_t ended = one_visit_then(nothing);
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 100, 30);
  NEAR(b.box.cat_in_since(ended + 30), true, 0);
}
static void test_in_when_the_power_came_back() {
  const time_t ended = one_visit_then(an_hour_without_power);
  Box b(ESP_RST_POWERON);
  b.at(LEVEL_G + 60 + CAT_G, 20, 15);
  b.at(LEVEL_G + 65, 30);
  NEAR(b.box.cat_in_since(ended + 1800), true, 0);
}
static void test_crash_after_a_visit() {
  time_t ended;
  {
    Box b(ESP_RST_POWERON);
    b.at(LEVEL_G, 20);
    b.box.reset_clean();
    b.box.set_cat_weight(0, CAT_G / 1000);
    b.at(LEVEL_G, 20);
    b.visit(LEVEL_G, 60);
    ended = now() - 12;
  }
  Box b(ESP_RST_PANIC);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.last_visit(), ended, 2);
  NEAR(b.box.cat_in_since(ended - 30), true, 0);
}
/** Without totals to doubt, as after an update that wasn't followed by a clean. */
static void test_power_cut_before_the_first_clean() {
  one_visit_then([] {
    fake_flash.written.erase(1944399030U ^ 0x0ca75003);
    fake_flash.flash = fake_flash.written;
  });
  time_t cut;
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 60, 30);
    cut = now();
    b.shut_down();
  }
  an_hour_without_power();
  Box b(ESP_RST_POWERON);
  NEAR(b.box.cat_in_since(cut + 1800), true, 0);
  b.at(LEVEL_G + 160, 30);
  NEAR(b.box.cat_in_since(cut + 1800), true, 0);
  UNKNOWN(b.waste.state);
}
/** The time it was weighed, not the time it started. */
static void test_weighed_before_the_clock_is_set() {
  one_visit_then(an_hour_without_power);
  fake_clock_set = false;
  Box b(ESP_RST_POWERON);
  const time_t start = now();
  b.at(LEVEL_G + 110, 60);
  set_clock(b);
  NEAR(b.box.cat_in_since(start + 4), true, 0);
  NEAR(b.box.cat_in_since(start + 30), false, 0);
}

/** What one start found is no news to the next. */
static void not_sure_only_once(float g) {
  {
    Box b(ESP_RST_SW);
    b.at(g, 30);
    b.shut_down();
  }
  fake_ms += 3600 * 1000;
  for (int i = 0; i < 2; i++) {
    Box b(ESP_RST_DEEPSLEEP);
    const time_t start = now();
    b.at(g, 30);
    NEAR(b.box.cat_in_since(start - 1800), false, 0);
    b.shut_down();
  }
}
static void test_heavier_is_news_once() {
  one_visit_then(nothing);
  not_sure_only_once(LEVEL_G + 100);
}
static void test_lighter_is_news_once() {
  one_visit_then(nothing);
  not_sure_only_once(LEVEL_G + 30);
}
static void test_heavier_then_lighter_is_news_once() {
  one_visit_then([] {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 100, 30);
    b.shut_down();
  });
  not_sure_only_once(LEVEL_G + 30);
}
static void test_a_visit_after_it_started_lighter() {
  one_visit_then(nothing);
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 20, 60);
  const time_t at = now();
  b.at(LEVEL_G + 2000, 40, 15);  // a cat it doesn't know
  b.at(LEVEL_G + 50, 30);
  NEAR(b.box.cat_in_since(at), true, 0);
}
static void test_crash_after_it_was_weighed() {
  const time_t ended = one_visit_then(nothing);
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 60 + CAT_G, 20, 15);
    b.at(LEVEL_G + 65, 12);
    NEAR(b.box.in_use(), false, 0);
  }
  Box b(ESP_RST_PANIC);
  b.at(LEVEL_G + 65, 30);
  NEAR(b.box.cat_in_since(ended + 30), true, 0);
}

static void in_and_then_another_start(bool crash) {
  const time_t ended = one_visit_then(nothing);
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 60 + CAT_G, 20, 15);
    if (!crash) b.shut_down();
  }
  Box b(crash ? ESP_RST_PANIC : ESP_RST_SW);
  b.at(LEVEL_G + 65, 30);
  NEAR(b.box.cat_in_since(ended + 30), true, 0);
}
static void test_in_and_restarted_again() { in_and_then_another_start(false); }
static void test_in_and_crashed() { in_and_then_another_start(true); }

// ---- What is a visit ----

static void test_a_top_up_is_no_visit() {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  b.at(LEVEL_G + 600, 5, 100);
  b.at(LEVEL_G + 1060, 90);
  NEAR(b.other[0].state, 1000, 20);
  NEAR(b.box.last_visit(), ended, 2);
}
static void test_a_touch_is_no_visit() {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  b.at(LEVEL_G + 90, 30);  // under 10 s, though it left something
  NEAR(b.box.last_visit(), ended, 2);
}
/** The cat was scored when the timeout ran out; this is only it leaving. */
static void test_a_still_cat_that_left_nothing() {
  Box b(ESP_RST_POWERON);
  one_visit(b);
  b.at(LEVEL_G + 60 + CAT_G, 5, 15);
  b.at(LEVEL_G + 60 + CAT_G, 150, 3);
  b.at(LEVEL_G + 60, 60);
  NEAR(b.box.last_visit(), now() - 52, 2);
}
/** One it doesn't know, that left nothing: the timeout isn't when it left. */
static void test_when_a_still_unknown_cat_left() {
  Box b(ESP_RST_POWERON);
  one_visit(b);
  b.at(LEVEL_G + 60 + 3000, 5, 15);
  b.at(LEVEL_G + 60 + 3000, 400, 3);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.last_visit(), now() - 22, 2);
}
/** Longer than the box can look back on without a journal. */
static void test_a_visit_without_a_verdict() {
  Box b(ESP_RST_POWERON);
  one_visit(b);
  for (int i = 0; i < SA_RING / 20 + 30; i++)  // too restless for the timeout
    b.at(LEVEL_G + 60 + CAT_G, 1), b.at(LEVEL_G + 100 + CAT_G, 1);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.last_visit(), now() - 22, 2);
}

/** Too short to be seen as a scoop, so waste and visits are off. It is what a late scoop is reported for. */
static void test_a_short_scoop_is_no_visit() {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  for (int i = 0; i < 8; i++) b.at(LEVEL_G + 260, 1), b.at(LEVEL_G - 50, 1);
  b.at(LEVEL_G, 30);
  NEAR(b.waste.state, 60, 3);  // it did go unseen
  NEAR(b.box.last_visit(), ended, 2);
}
static void test_a_bump_is_no_visit() {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  for (int i = 0; i < 3; i++) b.at(LEVEL_G + 360, 0.5), b.at(LEVEL_G + 60, 0.5);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.last_visit(), ended, 2);
}
static void test_taking_the_box_off_is_no_visit() {
  Box b(ESP_RST_POWERON);
  const time_t ended = one_visit(b);
  b.at(800, 3, 300);
  b.at(0, 60);
  NEAR(b.box.last_visit(), ended, 2);
}
/** Its weight isn't known, so only what it left tells. */
static void test_an_unknown_cat_that_left_something() {
  Box b(ESP_RST_POWERON);
  one_visit(b);
  b.at(LEVEL_G + 2000, 40, 15);
  b.at(LEVEL_G + 100, 30);
  NEAR(b.box.last_visit(), now() - 22, 2);
}
static void test_a_cat_that_left_nothing() {
  Box b(ESP_RST_POWERON);
  one_visit(b);
  b.visit(LEVEL_G + 60, 0);
  NEAR(b.box.last_visit(), now() - 12, 2);
}
/** Through two timeouts: the box takes it for litter by then. */
static void test_a_cat_that_sleeps_in_it() {
  Box b(ESP_RST_POWERON);
  one_visit(b);
  const time_t came = now();
  b.at(LEVEL_G + 60 + CAT_G, 20, 15);
  for (int i = 0; i < 2; i++) b.at(LEVEL_G + 60 + CAT_G + 40, 1), b.at(LEVEL_G + 60 + CAT_G, 140, 3);
  NEAR(b.box.in_use(), false, 0);
  NEAR(b.box.cat_in_since(came), true, 0);
  b.at(LEVEL_G + 100, 60);
  NEAR(b.box.cat_in_since(came), true, 0);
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
      T(when_a_still_unknown_cat_left),
      T(in_and_restarted_again), T(in_and_crashed),
      T(heavier_is_news_once), T(lighter_is_news_once), T(heavier_then_lighter_is_news_once), T(a_visit_after_it_started_lighter), T(crash_after_it_was_weighed),
      T(none_yet), T(when_it_ended), T(a_scoop_is_no_visit), T(when_a_still_cat_left), T(kept_after_an_update),
      T(kept_after_deep_sleep), T(power_cut_same_weight), T(power_cut_other_weight),
      T(dated_once_the_clock_is_set), T(undated_before_a_restart),
      T(undated_visit_counts_as_since), T(undated_power_cut_counts_as_since), T(visits_of_an_older_build),
      T(no_flash_writes_at_rest), T(not_sure_until_it_is_weighed), T(in_during_an_update), T(the_cat_woke_it),
      T(the_cat_woke_it_and_left_little), T(came_and_went_during_an_update), T(in_when_the_power_came_back),
      T(crash_after_a_visit), T(power_cut_before_the_first_clean), T(weighed_before_the_clock_is_set), T(a_top_up_is_no_visit), T(a_touch_is_no_visit),
      T(a_still_cat_that_left_nothing), T(a_visit_without_a_verdict), T(a_short_scoop_is_no_visit),
      T(a_bump_is_no_visit), T(taking_the_box_off_is_no_visit), T(an_unknown_cat_that_left_something),
      T(a_cat_that_left_nothing), T(a_cat_that_sleeps_in_it),
  };
  return run_tests(tests);
}
