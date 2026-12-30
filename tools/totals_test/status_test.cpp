// What the box says of itself, for whoever sends it on, and how a calibration ended.
#include "test_box.h"

static time_t now() { return 1798000000 + fake_ms / 1000; }
static void set_clock(Box &b) {
  fake_clock_set = true;
  b.clock.on_sync();
}
#define SAME(a, b) \
  do { \
    const std::string a_ = (a) ? (a) : "(null)", b_ = (b); \
    if (a_ != b_) { \
      printf("  line %d: %s is %s, not %s\n", __LINE__, #a, a_.c_str(), b_.c_str()); \
      failures++; \
    } \
  } while (0)

/** Scooped just now, with Luna's weight known. */
struct Ready : Box {
  Ready() : Box(ESP_RST_POWERON) {
    at(LEVEL_G, 20);
    box.reset_clean();
    box.set_cat_weight(0, CAT_G / 1000);
    at(LEVEL_G, 20);
  }
};

static void test_at_rest() {
  Ready b;
  const BoxStatus s = b.box.status();
  NEAR(s.waste_g, 0, 0);
  NEAR(s.visits_since_clean, 0, 0);
  NEAR(s.litter_kg, 3.5, 0.001);
  NEAR(s.litter_now_kg, 3.5, 0.001);
  NEAR(s.scale_kg, 5, 0.001);
  NEAR(s.tared_kg, 0, 0.001);
  NEAR(s.box_g, BOX_G, 0);
  NEAR(s.litter_full_kg, 4, 0);
  NEAR(s.deep_clean_days, 30, 0);
  NEAR(s.classification_g, 4, 0);
  SAME(s.box_state, "normal");
  NEAR(s.still, true, 0);
  NEAR(s.cat_inside, false, 0);
  NEAR(s.last_visit.type == nullptr, true, 0);
  NEAR(s.last_maintenance.type == nullptr, true, 0);
}
static void test_before_the_first_reading() {
  Box b(ESP_RST_POWERON);
  const BoxStatus s = b.box.status();
  NEAR(std::isnan(s.waste_g) && std::isnan(s.scale_kg) && std::isnan(s.litter_now_kg) && std::isnan(s.wobble_g), true, 0);
  NEAR(s.box_state == nullptr, true, 0);
  NEAR(s.still, false, 0);
  NEAR(s.deep_clean_due, 0, 0);
}
static void test_with_a_cat_in_it() {
  Ready b;
  b.at(LEVEL_G + CAT_G, 1);
  NEAR(b.box.status().still, false, 0);
  b.at(LEVEL_G + CAT_G, 10);
  const BoxStatus s = b.box.status();
  NEAR(s.still, true, 0);  // the cat sits
  NEAR(s.cat_inside, true, 0);
  NEAR(std::isnan(s.litter_now_kg), true, 0);
  NEAR(s.tared_kg, CAT_G / 1000, 0.05);
}
static void test_litter_right_now_without_the_waste() {
  Ready b;
  b.visit(LEVEL_G, 60);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.status().waste_g, 60, 2);
  NEAR(b.box.status().litter_now_kg, 3.5, 0.003);
  b.box.empty_box_weight()->change(0);  // not set
  NEAR(std::isnan(b.box.status().litter_now_kg), true, 0);
}
static void test_a_visit() {
  Ready b;
  b.at(LEVEL_G + 2500, 0.3);
  b.at(LEVEL_G + CAT_G, 10, 60);
  b.at(LEVEL_G + CAT_G, 20, 1);  // squats
  b.at(LEVEL_G + CAT_G, 10, 60);
  b.at(LEVEL_G + 2500, 0.3);
  b.at(LEVEL_G + 60, 20);
  const time_t ended = now() - 12;
  b.at(LEVEL_G + 60, 60);
  const BoxStatus s = b.box.status();
  NEAR(s.last_visit.at, ended, 2);
  SAME(s.last_visit.cat.data(), "Luna");
  NEAR(s.last_visit.type != nullptr, true, 0);
  NEAR(s.last_visit.duration_s, 48, 6);
  NEAR(s.visits_today[0], 1, 0);
  NEAR(s.pees_today[0] + s.poops_today[0], 1, 0);
  NEAR(s.last_maintenance.type == nullptr, true, 0);
}
/** Its leaving is an event of its own, and no second visit. */
static void test_a_cat_that_slept_in_it() {
  Ready b;
  b.at(LEVEL_G + CAT_G, 20, 15);
  b.at(LEVEL_G + CAT_G + 40, 1);
  b.at(LEVEL_G + CAT_G, 140, 3);
  const VisitSummary slept = b.box.status().last_visit;
  NEAR(slept.duration_s > 60, true, 0);
  NEAR(std::isnan(b.box.status().litter_now_kg), true, 0);
  b.at(LEVEL_G + CAT_G, 20, 60);
  b.at(LEVEL_G + 100, 60);
  NEAR(b.box.status().last_visit.at, slept.at, 0);
  NEAR(b.box.status().last_visit.duration_s, slept.duration_s, 0);
}
static void test_a_visit_of_an_unknown_cat() {
  Ready b;
  b.box.set_cat_weight(0, 2);
  b.visit(LEVEL_G, 60);
  b.at(LEVEL_G + 60, 30);
  NEAR(b.box.status().last_visit.type != nullptr, true, 0);
  SAME(b.box.status().last_visit.cat.data(), "");
}
static void test_a_visit_before_the_clock_is_set() {
  fake_clock_set = false;
  Ready b;
  b.visit(LEVEL_G, 60);
  const uint32_t ended_ms = fake_ms - 12000;
  b.at(LEVEL_G + 60, 60);
  NEAR(b.box.status().last_visit.type != nullptr, true, 0);
  NEAR(b.box.status().last_visit.at, 0, 0);
  set_clock(b);
  NEAR(b.box.status().last_visit.at, 1798000000 + ended_ms / 1000, 2);
}
static void test_a_scoop() {
  Ready b;
  b.visit(LEVEL_G, 60);
  b.at(LEVEL_G + 60, 30);
  b.scoop(LEVEL_G + 60, LEVEL_G - 40);
  b.at(LEVEL_G - 40, 30);
  const BoxStatus s = b.box.status();
  SAME(s.last_maintenance.type, "scoop");
  NEAR(s.last_maintenance.at, now() - 42, 3);
  NEAR(std::isnan(s.last_maintenance.added_g), true, 0);
  SAME(s.last_visit.cat.data(), "Luna");  // still the last visit
}
static void test_a_top_up() {
  Ready b;
  b.at(LEVEL_G + 600, 5, 100);
  b.at(LEVEL_G + 1000, 90);
  SAME(b.box.status().last_maintenance.type, "top_up");
  NEAR(b.box.status().last_maintenance.added_g, 1000, 10);
  NEAR(b.box.status().last_visit.type == nullptr, true, 0);
}

static void test_a_deep_clean_reported_late() {
  Ready b;
  const time_t then = now() - 86400;
  b.box.reset_deep_clean(then);
  NEAR(b.box.litter_changed(), then, 0);
  NEAR(b.box.status().deep_clean_due, then + 30 * 86400, 0);
  b.box.reset_deep_clean();
  NEAR(b.box.litter_changed(), now(), 0);
}
static void test_a_cat_by_its_name() {
  Ready b;
  NEAR(b.box.cat_place("lUNA"), 0, 0);
  NEAR(b.box.cat_place("Tom"), -1, 0);
  NEAR(b.box.cat_place(""), -1, 0);  // not the first place that is free
  b.box.add_cat("Tom", 3);
  NEAR(b.box.cats_changing(), true, 0);
  b.at(LEVEL_G, 1);
  NEAR(b.box.cats_changing(), false, 0);
}
static void test_save_now_outlasts_a_power_cut() {
  {
    Ready b;
    b.box.set_cat_weight(0, 4.2f);
    b.box.save_now();
  }
  power_cut();
  Box b(ESP_RST_POWERON);
  NEAR(b.box.cat_weight(0), 4.2, 0.001);
}

// ---- Calibrating. In counts, as in calibration_test.cpp: at() takes thousandths of one. ----

static constexpr float ZERO = 1e8f, KG = 5e7f, QUIET = 5e4f;

static void test_how_far_a_calibration_is() {
  Box b(ESP_RST_POWERON);
  b.at(ZERO, 5, QUIET);
  NEAR(b.box.calibration_state() == nullptr, true, 0);
  b.box.calibrate_tare();
  SAME(b.box.calibration_state(), "taring");
  NEAR(b.box.calibrating(), true, 0);
  b.at(ZERO, 6, QUIET);
  SAME(b.box.calibration_state(), "tared");
  NEAR(b.box.calibrating(), false, 0);
  SAME(b.box.calibration_error(), "");
  b.at(ZERO + 5 * KG, 5, QUIET);
  b.box.calibrate_weight(5);
  SAME(b.box.calibration_state(), "weighing");
  b.at(ZERO + 5 * KG, 6, QUIET);
  NEAR(b.box.calibration_state() == nullptr, true, 0);
  SAME(b.box.calibration_error(), "");
}
static void test_why_a_calibration_failed() {
  Box b(ESP_RST_POWERON);
  b.at(ZERO, 5, QUIET);
  b.box.calibrate_tare();
  b.at(ZERO, 20, 100 * QUIET);
  NEAR(b.box.calibrating(), false, 0);
  NEAR(strlen(b.box.calibration_error()) > 10, true, 0);
  // The next step starts afresh.
  b.box.calibrate_tare();
  SAME(b.box.calibration_error(), "");
  b.at(ZERO, 20, QUIET);
  SAME(b.box.calibration_state(), "tared");
  // Nothing was put on: it can be tried again.
  b.box.calibrate_weight(5);
  b.at(ZERO, 20, QUIET);
  NEAR(strlen(b.box.calibration_error()) > 10, true, 0);
  SAME(b.box.calibration_state(), "tared");
}
static void test_a_second_step_taken_for_the_first_did_not_work() {
  Box b(ESP_RST_POWERON);
  b.at(ZERO, 5, QUIET);
  b.box.calibrate_tare();
  b.at(ZERO, 6, QUIET);
  b.at(ZERO + 5 * KG, 5, QUIET);
  b.box.calibrate_weight(5);
  b.at(ZERO + 5 * KG, 6, QUIET);
  // The wrong way round: the weight first, then the bare board.
  b.box.calibrate_tare();
  b.at(ZERO + 5 * KG, 6, QUIET);
  b.at(ZERO, 5, QUIET);
  b.box.calibrate_weight(5);
  b.at(ZERO, 6, QUIET);
  SAME(b.box.calibration_state(), "tared");
  NEAR(strlen(b.box.calibration_error()) > 10, true, 0);
}

int main() {
  const Test tests[] = {
      T(at_rest), T(before_the_first_reading), T(with_a_cat_in_it), T(litter_right_now_without_the_waste), T(a_visit), T(a_cat_that_slept_in_it),
      T(a_visit_of_an_unknown_cat), T(a_visit_before_the_clock_is_set), T(a_scoop), T(a_top_up),
      T(a_deep_clean_reported_late), T(a_cat_by_its_name), T(save_now_outlasts_a_power_cut),
      T(how_far_a_calibration_is), T(why_a_calibration_failed), T(a_second_step_taken_for_the_first_did_not_work)};
  return run_tests(tests);
}
