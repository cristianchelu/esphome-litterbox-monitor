// What becomes of waste, visits and litter when the box restarts or loses power.
#include "../../components/litterbox/litterbox.h"

#include <sys/wait.h>
#include <unistd.h>

using namespace esphome;
using namespace esphome::litterbox;

static constexpr float BOX_G = 1500, LEVEL_G = 5000, CAT_G = 4600;

/** One box, from its start until it loses power. Flash outlives it. */
struct Box {
  Litterbox box;
  sensor::Sensor scale;
  time::RealTimeClock clock;
  sensor::Sensor waste, visits, litter, level, other[17];
  text_sensor::TextSensor text[3];
  binary_sensor::BinarySensor binary[5];
  event::Event maintenance;
  Setting box_g{BOX_G}, full{4.0f}, interval{30}, threshold{4}, known{1000};
  std::vector<std::unique_ptr<CatSensor>> cats;

  explicit Box(esp_reset_reason_t why) {
    fake_reset_reason = why;
    // A crash loses what was saved but not synced; anything else shuts down first, or is a power_cut().
    if (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT ||
        why == ESP_RST_CPU_LOCKUP)
      fake_flash.lose_ram();
    get_box_monitor() = BoxMonitor{};
    get_analyzer() = StateAnalyzer{};
    box.set_scale(&scale);
    box.set_clock(&clock);
    for (size_t i = 0; i < MAX_CATS; i++) {
      for (const char *what : {"Weight", "Daily Visits", "Daily Pee", "Daily Poops"})
        cats.push_back(std::make_unique<CatSensor>(what));
      box.set_cat_sensors(i, cats[4 * i].get(), cats[4 * i + 1].get(), cats[4 * i + 2].get(), cats[4 * i + 3].get());
    }
    box.set_first_cats({"Luna"});
    box.set_waste_weight(&waste);
    box.set_visits_since_clean(&visits);
    box.set_litter_remaining(&litter);
    box.set_litter_level(&level);
    int n = 0;
    for (auto set : {&Litterbox::set_litter_added, &Litterbox::set_deep_clean_timer, &Litterbox::set_deep_clean_due,
                     &Litterbox::set_event_duration, &Litterbox::set_elimination_std_dev,
                     &Litterbox::set_scale_wobble, &Litterbox::set_measured_box_weight, &Litterbox::set_zero_drift,
                     &Litterbox::set_tared_weight, &Litterbox::set_raw_weight, &Litterbox::set_unfiltered_weight,
                     &Litterbox::set_calibration_last_performed})
      (box.*set)(&other[n++]);
    box.set_elimination_type(&text[0]);
    box.set_state_machine(&text[1]);
    box.set_box_state(&text[2]);
    box.set_activity(&binary[0]);
    box.set_occupancy(&binary[1]);
    box.set_vibration(&binary[2]);
    box.set_cat_event(&binary[3]);
    box.set_base_stability(&binary[4]);
    box.set_maintenance(&maintenance);
    box.set_empty_box_weight(&box_g);
    box.set_full_litter_weight(&full);
    box.set_litter_change_interval(&interval);
    box.set_classification_threshold(&threshold);
    box.set_calibration_known_weight(&known);
    box.set_vibration_off_delay(4);
    box.set_vibration_threshold(0.02f);
    box.set_activity_off_delay(4);
    box.set_spike_threshold(4);
    box.set_event_timeout(120);
    box.set_min_clean_event_duration(30);
    box.set_min_clean_event_weight(-20);
    box.set_box_off_tolerance(300);
    box.set_box_empty_tolerance(150);
    box.set_monitor_lift_threshold(1000);
    box.set_lift_return_tolerance(100);
    box.set_min_top_up_weight(300);
    box.set_top_up_settle_time(30);
    box.set_wobble_threshold(100);

    EntityBase::entity_keys = 1;
    for (Setting *s : {&box_g, &full, &interval, &threshold, &known}) s->setup();
    box.setup();
  }

  void tick() {
    fake_ms += 10;
    box.loop();
    box.run_timers();
    if (millis() % 60000 == 0) global_preferences->sync();  // flash_write_interval
  }
  /** `s` seconds at `g`, give or take `noise`. Uncalibrated, so a count is a kg. */
  void at(float g, float s, float noise = 0) {
    for (int i = 0; i < s * 10; i++) {
      for (int k = 0; k < 10; k++) tick();
      scale.publish_state((g + (i % 2 ? noise : -noise)) / 1000.0f);
    }
  }
  void silent(float s) {
    for (int i = 0; i < s * 100; i++) tick();
  }
  /** Luna, leaving `g` behind on `level`. */
  void visit(float level, float g) {
    at(level + 2500, 0.3);
    at(level + CAT_G, 40, 15);
    at(level + 2500, 0.3);
    at(level + g, 20);
  }
  /** From `level` down to `to`, long enough to be seen as one. */
  void scoop(float level, float to) {
    for (int i = 0; i < 20; i++) at(level + 200, 1), at(to - 50, 1);
    at(to, 20);
  }
  /** As ESPHome does before a restart or a sleep: the box first, then flash. */
  void shut_down() {
    box.on_shutdown();
    global_preferences->sync();
  }
};

static void power_cut() { fake_flash.lose_ram(); }

static int failures = 0;
#define NEAR(a, b, tol) \
  do { \
    const double a_ = (a), b_ = (b); \
    if (!(std::fabs(a_ - b_) <= (tol))) { \
      printf("  line %d: %s is %g, not %g\n", __LINE__, #a, a_, b_); \
      failures++; \
    } \
  } while (0)
#define UNKNOWN(a) \
  do { \
    if (!std::isnan(a)) { \
      printf("  line %d: %s is %g, not unknown\n", __LINE__, #a, (double) (a)); \
      failures++; \
    } \
  } while (0)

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

static void test_kept_after_any_crash() {
  for (auto why : {ESP_RST_INT_WDT, ESP_RST_WDT, ESP_RST_CPU_LOCKUP}) kept_after(why);
}
static void test_kept_after_a_restart_with_the_cat_in() {
  a_day_in_use();
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + CAT_G, 20, 15);
  b.at(LEVEL_G + 130, 30);
  has_totals(b, 90, 2);  // nobody counted that visit
  b.visit(LEVEL_G + 130, 30);
  has_totals(b, 160, 3);  // but its waste is there
}

// ---- A crash just after something happened ----

static void test_crash_after_a_visit() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 90, 30);
    b.visit(LEVEL_G + 90, 40);
  }
  Box b(ESP_RST_PANIC);
  has_totals(b, 130, 3);
  b.at(LEVEL_G + 130, 30);
  has_totals(b, 130, 3);
}
static void test_crash_after_a_scoop() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 90, 30);
    b.scoop(LEVEL_G + 90, LEVEL_G);
    has_totals(b, 0, 0);
  }
  Box b(ESP_RST_PANIC);
  has_totals(b, 0, 0);
  b.at(LEVEL_G, 30);
  b.visit(LEVEL_G, 50);
  has_totals(b, 50, 1);
}
static void test_crash_after_reset_clean() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 90, 30);
    b.box.reset_clean();
  }
  Box b(ESP_RST_PANIC);
  has_totals(b, 0, 0);
  b.at(LEVEL_G + 90, 30);
  has_totals(b, 0, 0);
}

// ---- Something going on as it starts, which opens no event ----

static void test_scooped_while_it_restarted() {
  a_day_in_use();
  Box b(ESP_RST_SW);
  b.at(LEVEL_G, 30);
  unknown(b);
  UNKNOWN(b.level.state);
}
static void test_scooping_woke_it() {
  a_day_in_use();
  Box b(ESP_RST_DEEPSLEEP);
  b.scoop(LEVEL_G + 90, LEVEL_G);
  unknown(b);
}
static void test_washed_box_put_back_woke_it() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 90, 20);
    b.at(800, 3, 300);
    b.at(0, 60);
    b.shut_down();
  }
  Box b(ESP_RST_DEEPSLEEP);
  b.at(BOX_G, 60);
  unknown(b);
  b.at(3500, 3, 300);
  b.at(LEVEL_G, 60);
  UNKNOWN(b.waste.state);
  UNKNOWN(b.visits.state);
  NEAR(b.litter.state, 3.5, 0.01);  // the refill it did see
}
static void test_scooped_off_the_board_across_a_restart() {
  a_day_in_use();
  Box b(ESP_RST_SW);
  b.at(0, 5);
  b.at(300, 1, 200);  // a hand on the bare board
  b.at(0, 30);
  has_totals(b, 90, 2);  // not back yet
  b.at(2500, 0.5, 300);
  b.at(LEVEL_G + 90 - 15, 30);
  has_totals(b, 90, 2);
}

static void put_back_after_sleep(float g, float waste) {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 90, 20);
    b.at(800, 3, 300);
    b.at(0, 60);
    b.shut_down();
  }
  Box b(ESP_RST_DEEPSLEEP);
  b.at(g, 60);
  if (std::isnan(waste)) return unknown(b);
  has_totals(b, waste, 2 + 1);  // lifting it off counts as a visit
}
static void test_put_back_washed_and_fuller() { put_back_after_sleep(LEVEL_G + 200, NAN); }
static void test_put_back_as_it_was() { put_back_after_sleep(LEVEL_G + 90, 90); }
/** Only the start is judged like that: from then on the box sees what happens. */
static void test_lighter_later_on_is_no_reason_to_doubt() {
  a_day_in_use();
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 90, 30);
  for (int i = 0; i < 3; i++) b.at(LEVEL_G + 300, 1), b.at(LEVEL_G, 1);
  b.at(LEVEL_G, 30);  // too short for a scoop
  NEAR(b.waste.state, 90, 3);
}

/** The next event is judged from the new level, or a visit that leaves less than went looks like a scoop. */
static void test_a_visit_after_it_started_lighter() {
  a_day_in_use();
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 60, 30);
  unknown(b);
  b.at(LEVEL_G + 2000, 40, 15);  // a cat it doesn't know
  b.at(LEVEL_G + 65, 30);
  unknown(b);
  NEAR(b.maintenance.fired.size(), 0, 0);
}
/** With a cat on it, that would tare the cat. */
static void test_a_still_cat_in_after_a_power_cut() {
  a_day_in_use();
  power_cut();
  Box b(ESP_RST_POWERON);
  b.at(LEVEL_G + CAT_G, 5, 15);
  b.at(LEVEL_G + CAT_G, 130, 3);
  NEAR(b.other[8].state, CAT_G / 1000 - 0.09, 0.02);
}

// ---- Power gone in the middle of a write ----

/** What comes back may be unknown, but never what was before. `drift_g` is saved ahead of the visit. */
static void power_gone_between_two_values(float drift_g) {
  a_day_in_use();
  const auto before = fake_flash.flash;
  int known = 0;
  for (int n = 0; n < 16; n++) {
    float end;
    fake_flash.flash = before;
    fake_flash.lose_ram();
    {
      Box b(ESP_RST_SW);
      b.at(LEVEL_G + 90, 65);  // so that ESPHome's own write stays out of the visit
      float g = LEVEL_G + 90;
      for (; g > LEVEL_G + 90 - drift_g; g -= 3) b.at(g, 5);
      fake_flash.sync();
      b.at(g, 5);  // saved, not written yet
      fake_flash.power_for = n;
      b.at(LEVEL_G + CAT_G, 20, 15);
      b.at(end = g + 40, 30);
    }
    power_cut();
    Box b(ESP_RST_POWERON);
    b.at(end, 30);
    if (std::isnan(b.waste.state)) continue;
    has_totals(b, 130, 3);
    known++;
  }
  NEAR(known > 0, true, 0);
}
static void test_power_gone_between_two_values() { power_gone_between_two_values(0); }
static void test_power_gone_between_two_values_after_a_drift() { power_gone_between_two_values(36); }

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
/** Drying litter and temperature move the zero without an event. */
static void test_power_cut_after_a_slow_drift() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 90, 30);
    for (int i = 1; i <= 15; i++) b.at(LEVEL_G + 90 - 3 * i, 5);
    b.shut_down();
  }
  has_totals(*back_at(LEVEL_G + 45), 90, 2);
}
static void test_brownout_is_a_power_cut() {
  a_day_in_use();
  for (auto why : {ESP_RST_BROWNOUT, ESP_RST_EXT, ESP_RST_UNKNOWN}) unknown(*back_at(LEVEL_G - 100, why));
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
static void test_reset_clean_without_a_reading() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.silent(10);
    b.box.reset_clean();
    has_totals(b, 90, 2);
    b.shut_down();
  }
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 90, 30);
  b.visit(LEVEL_G + 90, 40);
  has_totals(b, 130, 3);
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

/** Heavier at one start is still there at the next: only what changed since then counts. */
static void test_heavier_before_a_power_cut() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 130, 30);
    b.shut_down();
  }
  auto b = back_at(LEVEL_G + 130);
  has_totals(*b, 90, 2);
  b->visit(LEVEL_G + 130, 30);
  has_totals(*b, 160, 3);
}
static void test_scooped_after_it_started_heavier() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 130, 30);
    b.shut_down();
  }
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 95, 30);
  unknown(b);
}
/** Once the zero follows the scale again, what the start found is gone. */
static void test_heavier_then_sinks_back_then_a_restart() {
  a_day_in_use();
  float g = LEVEL_G + 90 + 25;
  {
    Box b(ESP_RST_SW);
    b.at(g, 30);
    for (; g > LEVEL_G + 90 - 30; g -= 2) b.at(g, 60);
    b.shut_down();
  }
  Box b(ESP_RST_SW);
  b.at(g, 30);
  has_totals(b, 90, 2);
}
static void test_crash_with_a_still_cat_in() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + CAT_G, 5, 15);
    b.at(LEVEL_G + CAT_G, 130, 3);
  }
  Box b(ESP_RST_PANIC);
  b.at(LEVEL_G + 130, 30);
  has_totals(b, 90, 2);
}
static void test_heavier_then_a_visit_then_a_restart() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 130, 30);
    b.visit(LEVEL_G + 130, 30);
    b.shut_down();
  }
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 160, 30);
  has_totals(b, 160, 3);
}
static void test_heavier_then_reset_clean_then_a_restart() {
  a_day_in_use();
  {
    Box b(ESP_RST_SW);
    b.at(LEVEL_G + 130, 30);
    b.box.reset_clean();
    b.shut_down();
  }
  Box b(ESP_RST_SW);
  b.at(LEVEL_G + 130, 30);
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

int main(int argc, char **argv) {
  struct { const char *name; void (*run)(); } tests[] = {
#define T(name) {#name, test_##name}
      T(heavier_then_sinks_back_then_a_restart),
      T(put_back_washed_and_fuller), T(put_back_as_it_was),
      T(heavier_before_a_power_cut), T(scooped_after_it_started_heavier), T(crash_with_a_still_cat_in), T(heavier_then_a_visit_then_a_restart), T(heavier_then_reset_clean_then_a_restart),
      T(a_visit_after_it_started_lighter), T(a_still_cat_in_after_a_power_cut),
      T(kept_after_an_update), T(kept_after_a_crash), T(kept_after_a_hang), T(kept_after_deep_sleep),
      T(kept_after_any_crash), T(kept_after_a_restart_with_the_cat_in), T(crash_after_a_visit),
      T(crash_after_a_scoop), T(crash_after_reset_clean), T(scooped_while_it_restarted), T(scooping_woke_it),
      T(washed_box_put_back_woke_it), T(scooped_off_the_board_across_a_restart), T(lighter_later_on_is_no_reason_to_doubt),
      T(power_cut_after_a_slow_drift), T(power_gone_between_two_values), T(power_gone_between_two_values_after_a_drift),
      T(reset_clean_without_a_reading), T(visits_add_up_after_a_restart), T(a_visit_just_before_sleep_is_kept), T(power_cut_same_weight),
      T(power_cut_a_little_lighter), T(brownout_is_a_power_cut), T(power_cut_lighter), T(power_cut_heavier),
      T(power_cut_with_the_cat_in), T(unknown_stays_unknown), T(known_again_after_a_clean),
      T(restart_before_it_looked), T(crash_before_it_looked), T(two_power_cuts_same_weight),
      T(clean_before_it_looked), T(scale_answers_late), T(box_away_then_back), T(deep_clean_before_it_looked), T(new_box_knows_nothing), T(what_older_builds_kept_is_not_read),
      T(adding_a_cat_keeps_them), T(no_flash_writes_at_rest),
  };
  int bad = 0;
  for (auto &t : tests) {
    // Each in a process of its own: the analyzer and the box tracker are globals.
    fflush(stdout);
    const pid_t pid = fork();
    if (pid == 0) {
      t.run();
      fflush(stdout);
      _exit(failures ? 1 : 0);
    }
    int status;
    waitpid(pid, &status, 0);
    if (status != 0) bad++;
    printf("%s %s\n", status == 0 ? "ok  " : "FAIL", t.name);
  }
  printf("%d of %d failed\n", bad, (int) (sizeof(tests) / sizeof(tests[0])));
  return bad ? 1 : 0;
}
