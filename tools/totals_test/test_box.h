#pragma once
// A whole box on a computer, and what the tests check it with.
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

  /** `before_setup`: what else is made with the box, as ESPHome makes everything before any setup(). */
  explicit Box(esp_reset_reason_t why, VisitStore::PublishFn sink = nullptr,
               const std::function<void(Litterbox &)> &before_setup = nullptr) {
    fake_reset_reason = why;
    fake_boot_ms = fake_ms;
    // A crash loses what was saved but not synced; anything else shuts down first, or is a power_cut().
    if (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT ||
        why == ESP_RST_CPU_LOCKUP)
      fake_flash.lose_ram();
    get_box_monitor() = BoxMonitor{};
    get_analyzer() = StateAnalyzer{};
    box.set_visit_sink(sink);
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
    box.set_calibration_noise(250);

    EntityBase::entity_keys = 1;
    for (Setting *s : {&box_g, &full, &interval, &threshold, &known}) s->setup();
    if (before_setup) before_setup(box);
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

inline void power_cut() { fake_flash.lose_ram(); }

inline int failures = 0;
#define NEAR(a, b, tol) \
  do { \
    const double a_ = (a), b_ = (b); \
    if (!(std::fabs(a_ - b_) <= (tol))) { \
      printf("  line %d: %s is %.10g, not %.10g\n", __LINE__, #a, a_, b_); \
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

struct Test {
  const char *name;
  void (*run)();
};
#define T(name) {#name, test_##name}

/** What main() returns. */
template<size_t N> int run_tests(const Test (&tests)[N]) {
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
  printf("%d of %d failed\n", bad, (int) N);
  return bad ? 1 : 0;
}
