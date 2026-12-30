// Calibrating: what is measured, what is refused, and what is left after that.
#include "test_box.h"

#define IS(a, want) \
  do { \
    if ((a) != (want)) { \
      printf("  line %d: %s is %s\n", __LINE__, #a, (a) ? "true" : "false"); \
      failures++; \
    } \
  } while (0)

// Counts as they come from the chip: at() takes thousandths of one.
static constexpr float COUNT = 1000;
static constexpr float ZERO = 100000;      // counts, the bare board
static constexpr float PER_KG = 50000;     // counts per kg, 50 a gram
static constexpr float QUIET = 50;         // counts, the noise of a healthy scale
static constexpr float KNOWN_KG = 5;

struct Bench : Box {
  Bench() : Box(ESP_RST_POWERON) { this->counts(ZERO, 5); }
  void counts(float level, float s, float noise = QUIET) { this->at(level * COUNT, s, noise * COUNT); }
  /** One reading, the next in line. */
  void one(float counts) {
    for (int k = 0; k < 10; k++) this->tick();
    this->scale.publish_state(counts);
  }
  void tare(float noise = QUIET) {
    this->box.calibrate_tare();
    this->counts(ZERO, 20, noise);
  }
  void weigh(float kg = KNOWN_KG, float noise = QUIET) {
    this->counts(ZERO + kg * PER_KG, 5, noise);
    this->box.calibrate_weight(KNOWN_KG);
    this->counts(ZERO + kg * PER_KG, 20, noise);
  }
  bool valid() const { return this->box.calibration().valid(); }
  void expect_right(float within = 0.001f) const {
    IS(this->valid(), true);
    NEAR(this->box.calibration().zero_counts, ZERO, 10);
    NEAR(this->box.calibration().counts_per_kg, PER_KG, PER_KG * within);
  }
};

static void test_two_quiet_steps_calibrate() {
  Bench b;
  b.tare();
  IS(b.box.calibration_tared(), true);
  IS(b.valid(), false);
  b.weigh();
  b.expect_right();
  IS(b.box.calibration_tared(), false);
}
/** One reading would be off by the noise: here 200 counts, 4 g. */
static void test_it_goes_by_the_average() {
  Bench b;
  b.tare(200);
  b.weigh(KNOWN_KG, 200);
  b.expect_right(0.0001f);
}
static void test_it_takes_five_seconds() {
  Bench b;
  b.box.calibrate_tare();
  b.counts(ZERO, 4.8);
  IS(b.box.calibration_tared(), false);
  b.counts(ZERO, 0.4);
  IS(b.box.calibration_tared(), true);
}
/** Below the spike filter or above it: the HX711 does both. */
static void test_a_wrong_reading_changes_nothing() {
  for (float wrong : {-2 * PER_KG, 30 * PER_KG, NAN}) {
    Bench b;
    b.box.calibrate_tare();
    b.counts(ZERO, 2);
    b.one(ZERO + wrong);
    b.counts(ZERO, 4);
    IS(b.box.calibration_tared(), true);
    b.counts(ZERO + KNOWN_KG * PER_KG, 5);
    b.box.calibrate_weight(KNOWN_KG);
    b.counts(ZERO + KNOWN_KG * PER_KG, 2);
    b.one(ZERO + KNOWN_KG * PER_KG + wrong);
    b.counts(ZERO + KNOWN_KG * PER_KG, 4);
    b.expect_right();
  }
}
/** The two that are left out may be on the same side. */
static void test_two_wrong_readings_change_nothing() {
  Bench b;
  b.box.calibrate_tare();
  b.counts(ZERO, 2);
  b.one(ZERO + 2 * PER_KG);
  b.one(ZERO + 3 * PER_KG);
  b.counts(ZERO, 3.2);
  IS(b.box.calibration_tared(), true);
  b.weigh();
  b.expect_right();
}
static void test_a_moving_board_gives_no_zero() {
  Bench b;
  b.tare(3000);
  IS(b.box.calibration_tared(), false);
  IS(b.box.in_use(), false);
}
static void test_it_waits_for_the_board_to_be_still() {
  Bench b;
  b.box.calibrate_tare();
  b.counts(ZERO + 20000, 6, 5000);
  IS(b.box.calibration_tared(), false);
  IS(b.box.in_use(), true);
  b.counts(ZERO, 6);
  IS(b.box.calibration_tared(), true);
  b.weigh();
  b.expect_right();
}
static void test_a_moving_weight_is_refused_and_the_zero_kept() {
  Bench b;
  b.tare();
  b.weigh(KNOWN_KG, 400);  // 8 g
  IS(b.valid(), false);
  IS(b.box.calibration_tared(), true);
  b.weigh();
  b.expect_right();
}
static void test_a_forgotten_weight_is_refused_and_the_zero_kept() {
  Bench b;
  b.tare();
  b.weigh(0.003f);  // some drift, 3 g
  IS(b.valid(), false);
  IS(b.box.calibration_tared(), true);
  b.weigh();
  b.expect_right();
}
/** Quiet enough in counts, but this scale has few of them to a gram. */
static void test_a_zero_too_noisy_in_grams_is_measured_again() {
  Bench b;
  b.tare(200);
  IS(b.box.calibration_tared(), true);
  b.weigh(KNOWN_KG / 3);  // 17 counts a gram, so that was 12 g
  IS(b.valid(), false);
  IS(b.box.calibration_tared(), false);
  b.tare();
  b.weigh();
  b.expect_right();
}
/** Cells of 20 kg: fewer counts to a gram, and the same noise. */
static void test_coarse_cells_calibrate() {
  Bench b;
  b.tare();
  b.counts(ZERO + KNOWN_KG * PER_KG / 2.5f, 5);
  b.box.calibrate_weight(KNOWN_KG);
  b.counts(ZERO + KNOWN_KG * PER_KG / 2.5f, 20);
  IS(b.valid(), true);
}
/** Wired the other way round, more weight is fewer counts. */
static void test_a_reversed_scale_calibrates() {
  Bench b;
  b.tare();
  b.counts(ZERO - KNOWN_KG * PER_KG, 5);
  b.box.calibrate_weight(KNOWN_KG);
  b.counts(ZERO - KNOWN_KG * PER_KG, 20);
  IS(b.valid(), true);
  NEAR(b.box.calibration().counts_per_kg, -PER_KG, 50);
}
/** Both ends of a 24-bit chip read perfectly still. */
static void test_a_scale_at_the_end_of_its_range_is_refused() {
  for (float end : {8388607.0f, -8388608.0f}) {
    Bench b;
    b.box.calibrate_tare();
    b.counts(end, 20, 0);
    IS(b.box.calibration_tared(), false);
    b.tare();
    b.box.calibrate_weight(KNOWN_KG);
    b.counts(end, 20, 0);
    IS(b.valid(), false);
  }
}
/** A chip that hangs repeats itself; a real one never does for 5 s. */
static void test_a_reading_that_never_changes_is_refused() {
  for (float stuck : {0.0f, -1.0f, ZERO + 1000}) {
    Bench b;
    b.box.calibrate_tare();
    b.counts(stuck, 20, 0);
    IS(b.box.calibration_tared(), false);
    b.tare();
    b.box.calibrate_weight(KNOWN_KG);
    b.counts(stuck, 20, 0);
    IS(b.valid(), false);
  }
}
static void test_a_zero_of_no_counts_is_a_zero() {
  Bench b;
  b.box.calibrate_tare();
  b.counts(0, 20);
  IS(b.box.calibration_tared(), true);
}
static void test_a_scale_that_goes_silent_is_refused() {
  Bench b;
  b.box.calibrate_tare();
  b.counts(ZERO, 2);
  b.silent(20);
  IS(b.box.calibration_tared(), false);
  IS(b.box.in_use(), false);
}
static void test_a_zero_left_alone_is_forgotten() {
  Bench b;
  b.tare();
  b.counts(ZERO, 14 * 60);
  IS(b.box.calibration_tared(), true);
  b.counts(ZERO, 2 * 60);
  IS(b.box.calibration_tared(), false);
  IS(b.box.in_use(), false);
}
/** The 15 minutes start again with every attempt. */
static void test_a_refused_weight_gives_more_time() {
  Bench b;
  b.tare();
  b.counts(ZERO, 13 * 60);
  b.weigh(KNOWN_KG, 400);
  b.counts(ZERO, 13 * 60);
  IS(b.box.calibration_tared(), true);
}
/**
 * The first step was lost unseen, so the press meant for the weight became the
 * first step, and the one on the bare board after that the second.
 */
static void test_the_steps_the_wrong_way_round_are_put_right() {
  Bench b;
  b.known.publish_state(KNOWN_KG * 1000);
  b.tare();
  b.weigh();
  b.box.calibrate_next();
  b.counts(ZERO, 16 * 60);  // forgotten
  b.counts(ZERO + KNOWN_KG * PER_KG, 5);
  b.box.calibrate_next();
  b.counts(ZERO + KNOWN_KG * PER_KG, 20);
  b.counts(ZERO, 5);
  b.box.calibrate_next();
  b.counts(ZERO, 20);
  b.expect_right();  // still the old one
  IS(b.box.calibration_tared(), true);
  b.counts(ZERO + KNOWN_KG * PER_KG, 5);
  b.box.calibrate_next();
  b.counts(ZERO + KNOWN_KG * PER_KG, 20);
  b.expect_right();
  IS(b.box.calibration_tared(), false);
}
static void test_new_wiring_the_other_way_round_calibrates() {
  Bench b;
  b.tare();
  b.weigh();
  b.box.calibrate_tare();
  b.counts(-ZERO, 20);
  b.counts(-ZERO - KNOWN_KG * PER_KG, 5);
  b.box.calibrate_weight(KNOWN_KG);
  b.counts(-ZERO - KNOWN_KG * PER_KG, 20);
  NEAR(b.box.calibration().counts_per_kg, -PER_KG, 50);
}
/** The event from taking the box off is still open, with what it read by the old calibration. */
static void test_the_old_zero_error_stays_out_of_the_new_calibration() {
  constexpr float DRIFT = 200 * PER_KG / 1000;
  Bench b;
  b.tare();
  b.weigh();
  b.counts(ZERO + DRIFT + 6 * PER_KG, 180);
  b.counts(ZERO + DRIFT, 1);
  b.box.calibrate_tare();
  b.counts(ZERO + DRIFT, 5.2);
  IS(b.box.calibration_tared(), true);
  b.counts(ZERO + DRIFT + KNOWN_KG * PER_KG, 1);
  b.box.calibrate_weight(KNOWN_KG);
  b.counts(ZERO + DRIFT + KNOWN_KG * PER_KG, 180);
  NEAR(b.box.calibration().zero_counts, ZERO + DRIFT, 50);
  NEAR(b.box.calibration().counts_per_kg, PER_KG, 50);
}
/** By an automation on one of the box's own sensors, later in the same loop. */
static void test_a_step_started_from_inside_the_loop() {
  Bench b;
  bool started = false;
  b.binary[0].add_on_state_callback([&](bool on) {
    if (started || !on) return;
    started = true;
    fake_ms += 3;
    b.box.calibrate_tare();
  });
  b.binary[0].publish_state(false);
  b.tare();
  b.weigh();
  b.counts(ZERO, 60);
  started = false;
  b.counts(ZERO + 6 * PER_KG, 20);
  IS(started, true);
  IS(b.box.calibration_tared(), true);
}
/** What it was calibrated to before stays until there is something better. */
static void test_a_refusal_leaves_the_old_calibration() {
  Bench b;
  b.tare();
  b.weigh();
  b.tare(3000);
  b.expect_right();
  b.tare();
  b.weigh(KNOWN_KG, 3000);
  b.expect_right();
}

int main() {
  const Test tests[] = {
      T(two_quiet_steps_calibrate), T(it_goes_by_the_average), T(it_takes_five_seconds),
      T(a_wrong_reading_changes_nothing), T(two_wrong_readings_change_nothing), T(a_moving_board_gives_no_zero), T(it_waits_for_the_board_to_be_still),
      T(a_moving_weight_is_refused_and_the_zero_kept), T(a_forgotten_weight_is_refused_and_the_zero_kept),
      T(a_zero_too_noisy_in_grams_is_measured_again), T(coarse_cells_calibrate), T(a_reversed_scale_calibrates),
      T(a_scale_at_the_end_of_its_range_is_refused), T(a_zero_of_no_counts_is_a_zero),
      T(a_scale_that_goes_silent_is_refused), T(a_zero_left_alone_is_forgotten),
      T(a_refusal_leaves_the_old_calibration), T(a_reading_that_never_changes_is_refused),
      T(a_refused_weight_gives_more_time), T(the_steps_the_wrong_way_round_are_put_right),
      T(new_wiring_the_other_way_round_calibrates), T(the_old_zero_error_stays_out_of_the_new_calibration),
      T(a_step_started_from_inside_the_loop),
  };
  return run_tests(tests);
}
