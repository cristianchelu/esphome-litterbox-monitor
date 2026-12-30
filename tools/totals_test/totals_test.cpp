// What becomes of waste, visits and litter when the box restarts or loses power.
#include "test_box.h"

static void has_totals(Box &b, float waste, float visits) {
  NEAR(b.waste.state, waste, 3);
  NEAR(b.visits.state, visits, 0);
}
static void unknown(Box &b) {
  UNKNOWN(b.waste.state);
  UNKNOWN(b.visits.state);
  UNKNOWN(b.litter.state);
}

/** A scooped box, then two visits that left 90 g. The scale now reads LEVEL_G + 90. */
static void a_day_in_use() {
  Box b(ESP_RST_POWERON);
  b.at(LEVEL_G, 20);
  b.box.reset_clean();
  b.box.set_cat_weight(0, CAT_G / 1000);
  b.at(LEVEL_G, 5);
  b.visit(LEVEL_G, 60);
  b.visit(LEVEL_G + 60, 30);
  has_totals(b, 90, 2);
  global_preferences->sync();  // ESPHome does, once a minute
}

// ---- Straight back ----

static void kept_after(esp_reset_reason_t why) {
  a_day_in_use();
  Box b(why);
  has_totals(b, 90, 2);  // at once
  NEAR(b.litter.state, 3.5, 0.01);
  NEAR(b.level.state, 87.5, 1);
  b.at(LEVEL_G + 90, 30);
  has_totals(b, 90, 2);
}
static void test_kept_after_an_update() { kept_after(ESP_RST_SW); }
static void test_kept_after_a_crash() { kept_after(ESP_RST_PANIC); }
static void test_kept_after_a_hang() { kept_after(ESP_RST_TASK_WDT); }
static void test_kept_after_deep_sleep() { kept_after(ESP_RST_DEEPSLEEP); }

static void test_visits_add_up_after_a_restart() {
  a_day_in_use();
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 90, 30);
  b.visit(LEVEL_G + 90, 40);
  has_totals(b, 130, 3);
}

static void test_a_visit_just_before_sleep_is_kept() {
  a_day_in_use();
  {
    Box b(ESP_RST_DEEPSLEEP);
    b.at(LEVEL_G + 90, 20);
    b.visit(LEVEL_G + 90, 40);
    b.shut_down();
  }
  power_cut();  // nothing that was only in RAM
  Box b(ESP_RST_DEEPSLEEP);
  has_totals(b, 130, 3);
}

// ---- After a power cut ----

/** The box after a power cut, now at `g`. */
static std::unique_ptr<Box> back_at(float g, esp_reset_reason_t why = ESP_RST_POWERON) {
  power_cut();
  auto b = std::make_unique<Box>(why);
  unknown(*b);  // until it has looked
  b->at(g, 30);
  return b;
}

static void test_power_cut_same_weight() {
  a_day_in_use();
  auto b = back_at(LEVEL_G + 90 + 8);
  has_totals(*b, 90, 2);
  NEAR(b->litter.state, 3.5, 0.01);
}
static void test_power_cut_a_little_lighter() {
  a_day_in_use();
  has_totals(*back_at(LEVEL_G + 90 - 15), 90, 2);
}
static void test_brownout_is_a_power_cut() {
  a_day_in_use();
  unknown(*back_at(LEVEL_G - 100, ESP_RST_BROWNOUT));
}
static void test_power_cut_lighter() {
  a_day_in_use();
  auto b = back_at(LEVEL_G + 90 - 25);
  unknown(*b);
  UNKNOWN(b->level.state);
}
static void test_power_cut_heavier() {
  a_day_in_use();
  unknown(*back_at(LEVEL_G + 90 + 40));
}
static void test_power_cut_with_the_cat_in() {
  a_day_in_use();
  unknown(*back_at(LEVEL_G + CAT_G));
}
static void test_unknown_stays_unknown() {
  a_day_in_use();
  back_at(LEVEL_G + 130)->shut_down();
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 130, 30);
  unknown(b);
}
static void test_known_again_after_a_clean() {
  a_day_in_use();
  {
    auto b = back_at(LEVEL_G + 130);
    b->box.reset_clean();
    has_totals(*b, 0, 0);
    b->shut_down();
  }
  Box b(ESP_RST_SW);
  has_totals(b, 0, 0);
}

// ---- Before it could look ----

/** A restart may not skip the look that a power cut called for. */
static void test_restart_before_it_looked() {
  a_day_in_use();
  power_cut();
  {
    Box b(ESP_RST_POWERON);
    b.at(LEVEL_G - 100, 2);
    b.shut_down();
  }
  Box b(ESP_RST_SW);
  unknown(b);
  b.at(LEVEL_G - 100, 30);
  unknown(b);
}
static void test_crash_before_it_looked() {
  a_day_in_use();
  power_cut();
  {
    Box b(ESP_RST_POWERON);
    b.at(LEVEL_G - 100, 2);
  }
  power_cut();  // a crash loses what isn't in flash too
  Box b(ESP_RST_PANIC);
  unknown(b);
}
static void test_two_power_cuts_same_weight() {
  a_day_in_use();
  power_cut();
  { Box(ESP_RST_POWERON).at(LEVEL_G + 90, 2); }
  has_totals(*back_at(LEVEL_G + 90), 90, 2);
}
static void test_clean_before_it_looked() {
  a_day_in_use();
  power_cut();
  Box b(ESP_RST_POWERON);
  b.at(LEVEL_G + 90, 2);
  b.box.reset_clean();
  has_totals(b, 0, 0);
  b.at(LEVEL_G + 90, 30);
  has_totals(b, 0, 0);
}
static void test_scale_answers_late() {
  a_day_in_use();
  power_cut();
  Box b(ESP_RST_POWERON);
  b.silent(60);
  unknown(b);
  b.at(LEVEL_G + 90, 30);
  has_totals(b, 90, 2);
}
static void test_box_away_then_back() {
  a_day_in_use();
  power_cut();
  Box b(ESP_RST_POWERON);
  b.at(0, 30);
  unknown(b);
  b.at(2500, 0.5, 300);
  b.at(LEVEL_G + 90, 30);
  has_totals(b, 90, 2);
}
static void test_deep_clean_before_it_looked() {
  a_day_in_use();
  power_cut();
  Box b(ESP_RST_POWERON);
  b.at(0, 30);
  b.at(700, 0.5, 300);
  b.at(BOX_G, 30);
  b.at(LEVEL_G + 90, 60);  // refilled to the weight it had
  has_totals(b, 0, 0);
}

// ---- The rest ----

static void test_new_box_knows_nothing() {
  Box b(ESP_RST_POWERON);
  b.at(LEVEL_G, 30);
  unknown(b);
}
/** Builds before this kept something else, all zeros by then, under a key of its own. */
static void test_what_older_builds_kept_is_not_read() {
  fake_flash.written[1944399030U ^ 0x0ca75002] = std::vector<uint8_t>(16, 0);
  Box b(ESP_RST_SW);
  unknown(b);
}
static void test_adding_a_cat_keeps_them() {
  a_day_in_use();
  [[maybe_unused]] bool restarted = false;
  try {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 90, 20);
    b.box.add_cat("Milo", 4);
    b.at(LEVEL_G + 90, 20);
  } catch (Restart &) {
    restarted = true;
  }
#ifdef USE_API
  NEAR(restarted, true, 0);
#endif
  Box b(ESP_RST_SW);
  has_totals(b, 90, 2);
}
static void test_no_flash_writes_at_rest() {
  a_day_in_use();
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 90, 30);
  const auto before = fake_flash.written[1944399030U ^ 0x0ca75003];
  NEAR(before.empty(), false, 0);
  b.at(LEVEL_G + 91, 120);
  NEAR(fake_flash.written[1944399030U ^ 0x0ca75003] == before, true, 0);
}

int main() {
  const Test tests[] = {
      T(kept_after_an_update), T(kept_after_a_crash), T(kept_after_a_hang), T(kept_after_deep_sleep),
      T(visits_add_up_after_a_restart), T(a_visit_just_before_sleep_is_kept), T(power_cut_same_weight),
      T(power_cut_a_little_lighter), T(brownout_is_a_power_cut), T(power_cut_lighter), T(power_cut_heavier),
      T(power_cut_with_the_cat_in), T(unknown_stays_unknown), T(known_again_after_a_clean),
      T(restart_before_it_looked), T(crash_before_it_looked), T(two_power_cuts_same_weight),
      T(clean_before_it_looked), T(scale_answers_late), T(box_away_then_back), T(deep_clean_before_it_looked), T(new_box_knows_nothing), T(what_older_builds_kept_is_not_read),
      T(adding_a_cat_keeps_them), T(no_flash_writes_at_rest),
  };
  return run_tests(tests);
}
