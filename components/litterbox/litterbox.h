#pragma once
// The litter box, from the scale's raw counts to what the cat did.
//
//   scale (raw counts, 10 Hz) -> weight -> box tracking -> visit -> verdict
//
// It knows nothing of chips, ADCs, Home Assistant or MQTT. Those sit around
// it and use the "For whoever is listening" and "What can be asked of it"
// parts below. The analysis itself is in state_analyzer.h.
#include <array>
#include <cmath>
#include <vector>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/button/button.h"
#include "esphome/components/event/event.h"
#include "esphome/components/number/number.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/time/real_time_clock.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include "averaged_reading.h"
#include "cat_sensor.h"
#include "last_visit.h"
#include "slow_flag.h"
#include "state_analyzer.h"
#include "totals.h"
#include "visit_blob.h"
#include "visit_store.h"
#include "wobble_meter.h"

namespace esphome::litterbox {

#define LITTERBOX_ENTITY(type, name) \
 protected: \
  type *name##_{nullptr}; \
\
 public: \
  void set_##name(type *entity) { this->name##_ = entity; }

#define LITTERBOX_TUNING(type, name) \
 protected: \
  type name##_{}; \
\
 public: \
  void set_##name(type value) { this->name##_ = value; }

/** A number the owner sets, kept in flash. */
class Setting : public number::Number, public Component {
 public:
  explicit Setting(float first) : first_(first) {}
  void setup() override;
  float get_setup_priority() const override { return setup_priority::HARDWARE; }
  /** As from Home Assistant, but the limits are the caller's to check. */
  void change(float value) { this->control(value); }

 protected:
  void control(float value) override;
  float first_;
  ESPPreferenceObject pref_;
};

enum class ButtonAction : uint8_t { RESET_CLEAN, RESET_DEEP_CLEAN, CALIBRATE };

class Litterbox;

class ActionButton : public button::Button {
 public:
  ActionButton(Litterbox *box, ButtonAction action) : box_(box), action_(action) {}

 protected:
  void press_action() override;
  Litterbox *box_;
  ButtonAction action_;
};

/**
 * A value that survives reboots, written when it has changed. `key` is where
 * the YAML globals of earlier versions kept it, so an update keeps the
 * calibration and the cats.
 */
template<typename T> class Kept {
 public:
  explicit Kept(uint32_t key, T first = {}) : value(first), key_(key) {}
  /** False if there was nothing to load. */
  bool load() {
    this->pref_ = global_preferences->make_preference<T>(1944399030U ^ this->key_);
    const bool found = this->pref_.load(&this->value);
    this->saved_ = this->value;
    return found;
  }
  void save() {
    if (memcmp(&this->value, &this->saved_, sizeof(T)) == 0) return;
    this->pref_.save(&this->value);
    this->saved_ = this->value;
  }
  T value;

 private:
  uint32_t key_;
  T saved_{};
  ESPPreferenceObject pref_;
};

static constexpr size_t MAX_CATS = SA_MAX_CATS;

/** UTF-8, ends with a 0. Empty: no cat has this place. */
using CatName = std::array<char, 24>;

struct CatSensors {
  CatSensor *weight, *daily_visits, *daily_pees, *daily_poops;
  std::array<CatSensor *, 4> all() const { return {weight, daily_visits, daily_pees, daily_poops}; }
};

/** kg = (counts - zero_counts) / counts_per_kg. The zero follows the bare board's drift. */
struct Calibration {
  float zero_counts, counts_per_kg;
  time_t at;  // 0 = never, or without a clock
  bool valid() const {
    return std::isfinite(this->zero_counts) && std::isfinite(this->counts_per_kg) && this->counts_per_kg != 0.0f &&
           this->counts_per_kg != 1.0f;
  }
};

/** The last visit since the box started. */
struct VisitSummary {
  time_t at{0};               // when it ended; 0 = the clock isn't set yet
  CatName cat{};              // empty: it matched none
  const char *type{nullptr};  // null: there was none
  int duration_s{0};
};
/** The last time somebody saw to the box, as it noticed by itself since it started. */
struct MaintenanceSummary {
  time_t at{0};
  const char *type{nullptr};  // null: there was none
  float added_g{NAN};         // litter, by a top-up or a deep clean
};

/** All that the box knows of itself. NAN = unknown. */
struct BoxStatus {
  float waste_g, visits_since_clean, litter_kg;
  float box_g, litter_full_kg;  // 0 = not set
  float deep_clean_days, classification_g;
  time_t deep_clean_due;    // 0 = no deep clean known
  float scale_kg, tared_kg;  // all that stands on the scale; without the tare
  float litter_now_kg;       // by the weight right now; NAN unless the box is at rest
  const char *box_state;     // null in the first second
  bool base_unstable, cat_inside, still;
  float zero_drift_g, wobble_g, measured_box_g;
  std::array<int, MAX_CATS> visits_today, pees_today, poops_today;
  VisitSummary last_visit;
  MaintenanceSummary last_maintenance;
};

class Litterbox : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  void on_shutdown() override;
  // With the sensors: the scale is read while Wi-Fi is still connecting.
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_scale(sensor::Sensor *scale) { this->scale_ = scale; }
  void set_clock(time::RealTimeClock *clock) { this->clock_ = clock; }
  void set_cat_sensors(size_t cat, CatSensor *weight, CatSensor *visits, CatSensor *pees, CatSensor *poops) {
    this->cat_sensors_[cat] = {weight, visits, pees, poops};
  }
  /** The cats of a box that has never had a list, in order. */
  void set_first_cats(std::vector<const char *> names) { this->first_cats_ = std::move(names); }

  // ---- For whoever is listening ----

  /**
   * Takes each finished visit record (visit_blob.h), oldest first, until it
   * answers true. Called from the journal's own task, and may block. Without
   * one, records are not kept. Set it before setup.
   */
  void set_visit_sink(VisitStore::PublishFn sink) { this->visit_sink_ = std::move(sink); }
  /** The sink can take records again (the broker is back). */
  void send_visits() { get_visit_store().kick(); }
  /** Finished, but not taken by the sink yet. */
  int unsent_visits() const { return get_visit_store().pending(); }

  /**
   * Whether sleeping or restarting now would cut something short. Has no time
   * limit: it stays true while the broker is away.
   */
  bool is_busy() const { return this->in_use() || this->unsent_visits() > 0; }
  /**
   * The same without the unsent visits, which are safe in flash. No time limit
   * here either: something heavy left in the box that the scale never reads
   * quite still keeps it true. So does a calibration left after its first step,
   * for 15 minutes.
   * False while the box is off the board, once that is quiet.
   */
  bool in_use() const;

  /**
   * When the last visit ended, by a cat it knew or one that left something; 0 =
   * none yet, or before the clock was set.
   */
  time_t last_visit() const { return this->last_visit_.value.at == UNDATED ? 0 : this->last_visit_.value.at; }
  /**
   * Whether a cat has been in since `at`, or may have been: one can come and go
   * unseen while the box starts or has no power, so then it is yes unless the
   * box weighs the same and nothing over 0.9 kg was in as it started. A scoop
   * reported late is only right if not, as reset_clean() would lose that visit's
   * waste. Ask once the clock is set.
   */
  bool cat_in_since(time_t at) const;

  Calibration calibration() const {
    return {this->calibration_tare_.value, this->calibration_coefficient_.value, this->calibrated_at_.value};
  }

  BoxStatus status() const;

  /** Unix seconds; 0 while the clock isn't set. */
  time_t now() const;

  /** When the litter was last changed; 0 = not known. */
  time_t litter_changed() const { return this->litter_changed_.value; }

  /**
   * The cats, each in a place from 0 to MAX_CATS - 1 that it keeps until it is
   * removed. Empty for a place without one.
   */
  const char *cat_name(size_t cat) const { return this->wanted_names_[cat].data(); }
  /** What the box takes a cat to weigh, in kg; 0 = not set. */
  float cat_weight(size_t cat) const {
    return this->cat_changes_(cat) ? this->wanted_weights_[cat] : this->cat_weights_.value[cat];
  }
  /** How far from that, as a share, a reading still counts as that cat. */
  static float match_tolerance() { return StateAnalyzer::KNOWN_TOL; }
  /** The place of the cat with that name, capitals or not; -1 = there is none. */
  int cat_place(const std::string &name) const { return name.empty() ? -1 : this->find_cat_(name); }
  /** Whether a change of the cats is still to be carried out and saved. */
  bool cats_changing() const { return this->cats_wanted_; }

  // ---- What can be asked of it ----

  // The cats can change at any time, but not while one may be in the box: that
  // waits for the visit to end. Home Assistant then sees the new sensors after
  // a restart, which the box does by itself. All answer false when refused, and
  // cat_error() tells why.
  /** 0 kg: not weighed yet. The box can't recognise the cat until it is. */
  bool add_cat(const std::string &name, float kg);
  /** Forgets its weight and today's counts too. */
  bool remove_cat(const std::string &name);
  /** Keeps its weight and today's counts. */
  bool rename_cat(const std::string &name, const std::string &new_name);
  /** `cat` is its place; 0 kg clears it. */
  bool set_cat_weight(int cat, float kg);
  /** Why the last of these was refused; empty if it wasn't. */
  const char *cat_error() const { return this->cat_error_; }
  /** The box was scooped and it went unnoticed: zero here, waste and visits to 0. */
  void reset_clean();
  /** The litter was changed then; 0 = now. */
  void reset_deep_clean(time_t at = 0);
  /**
   * Two steps. Each averages 5 s of readings, and waits up to 15 s for 5 that
   * are steady. A refused second step can be repeated: the zero of the first is
   * kept for 15 minutes, unless that is what was wrong.
   */
  void calibrate_tare();
  void calibrate_weight(float known_kg);
  /** The next of the two, with the Calibration Known Weight setting. */
  void calibrate_next();
  /** Whether one of the steps is being weighed. */
  bool calibrating() const { return this->step_ != Step::NONE; }
  /** "taring", "tared" (the known weight can go on), "weighing", or null. */
  const char *calibration_state() const;
  /** What was wrong with the last step, once it is over; empty if nothing was. */
  const char *calibration_error() const { return this->calibration_error_; }
  bool calibration_tared() const { return !std::isnan(this->calibration_tare_new_); }

  /** Puts what has changed into flash now, not within a minute. */
  void save_now() { this->write_(); }

  // The settings, to read or change().
  Setting *empty_box_weight() const { return this->empty_box_weight_; }
  Setting *full_litter_weight() const { return this->full_litter_weight_; }
  Setting *litter_change_interval() const { return this->litter_change_interval_; }
  Setting *classification_threshold() const { return this->classification_threshold_; }

  LITTERBOX_ENTITY(sensor::Sensor, waste_weight)
  LITTERBOX_ENTITY(sensor::Sensor, visits_since_clean)
  LITTERBOX_ENTITY(sensor::Sensor, litter_remaining)
  LITTERBOX_ENTITY(sensor::Sensor, litter_level)
  LITTERBOX_ENTITY(sensor::Sensor, litter_added)
  LITTERBOX_ENTITY(sensor::Sensor, deep_clean_timer)
  LITTERBOX_ENTITY(sensor::Sensor, deep_clean_due)
  LITTERBOX_ENTITY(sensor::Sensor, event_duration)
  LITTERBOX_ENTITY(sensor::Sensor, elimination_std_dev)
  LITTERBOX_ENTITY(sensor::Sensor, scale_wobble)
  LITTERBOX_ENTITY(sensor::Sensor, measured_box_weight)
  LITTERBOX_ENTITY(sensor::Sensor, zero_drift)
  LITTERBOX_ENTITY(sensor::Sensor, tared_weight)
  LITTERBOX_ENTITY(sensor::Sensor, raw_weight)
  LITTERBOX_ENTITY(sensor::Sensor, unfiltered_weight)
  LITTERBOX_ENTITY(sensor::Sensor, calibration_last_performed)
  LITTERBOX_ENTITY(text_sensor::TextSensor, elimination_type)
  LITTERBOX_ENTITY(text_sensor::TextSensor, state_machine)
  LITTERBOX_ENTITY(text_sensor::TextSensor, box_state)
  LITTERBOX_ENTITY(binary_sensor::BinarySensor, activity)
  LITTERBOX_ENTITY(binary_sensor::BinarySensor, occupancy)
  LITTERBOX_ENTITY(binary_sensor::BinarySensor, vibration)
  LITTERBOX_ENTITY(binary_sensor::BinarySensor, cat_event)
  LITTERBOX_ENTITY(binary_sensor::BinarySensor, base_stability)
  LITTERBOX_ENTITY(event::Event, maintenance)
  LITTERBOX_ENTITY(Setting, empty_box_weight)
  LITTERBOX_ENTITY(Setting, full_litter_weight)
  LITTERBOX_ENTITY(Setting, litter_change_interval)
  LITTERBOX_ENTITY(Setting, classification_threshold)
  LITTERBOX_ENTITY(Setting, calibration_known_weight)

  LITTERBOX_TUNING(int, vibration_off_delay)
  LITTERBOX_TUNING(float, vibration_threshold)
  LITTERBOX_TUNING(int, activity_off_delay)
  LITTERBOX_TUNING(float, spike_threshold)
  LITTERBOX_TUNING(int, event_timeout)
  LITTERBOX_TUNING(int, min_clean_event_duration)
  LITTERBOX_TUNING(float, min_clean_event_weight)
  LITTERBOX_TUNING(float, box_off_tolerance)
  LITTERBOX_TUNING(float, box_empty_tolerance)
  LITTERBOX_TUNING(float, monitor_lift_threshold)
  LITTERBOX_TUNING(float, lift_return_tolerance)
  LITTERBOX_TUNING(float, min_top_up_weight)
  LITTERBOX_TUNING(int, top_up_settle_time)
  LITTERBOX_TUNING(float, wobble_threshold)
  LITTERBOX_TUNING(float, calibration_noise)

 protected:
  // One reading, in this order.
  void on_counts_(float counts);
  void track_box_(float kg);
  void record_(float kg);
  void on_level_(float kg);

  // The event: from the first activity until the scale is quiet again.
  void begin_event_();
  void end_event_();
  const StateResult *analyze_(int duration, int samples, bool long_enough, bool complete);
  void score_visit_(const StateResult &visit, int duration, bool continued, const BlobConfig &cfg);
  void score_cat_(const StateResult &visit, bool continued);
  void score_box_(const BoxEvent &box, float level_kg, float zero_g);
  bool score_waste_(bool long_enough, bool continued, float end_kg);
  void journal_(const BlobEnd &end, const BlobConfig &cfg);
  BlobConfig blob_config_() const;

  void tare_here_();
  void load_totals_();
  void restore_totals_();
  void judge_totals_();
  void load_last_visit_();
  void missed_visit_();
  void date_last_visit_();
  void configure_box_();
  void stamp_deep_clean_(time_t at = 0);
  void roll_daily_counters_();
  const char *calibration_step_(bool &zero_spoilt);
  void poll_calibration_();
  void set_calibration_zero_(const AveragedReading::Result &reading);
  void vibration_edge_(Edge edge);
  void activity_edge_(Edge edge);
  void set_cat_detected_(bool on);
  void set_waste_(float g);
  void set_visits_(float n);
  void set_litter_(float kg);
  void load_cats_();
  /** Whether its place is about to have another cat, or none. */
  bool cat_changes_(size_t cat) const {
    return !this->renamed_[cat] && this->wanted_names_[cat] != this->cat_names_.value[cat];
  }
  bool can_be_called_(const std::string &cat, int place);
  int find_cat_(const std::string &name) const;
  bool is_cat_sensor_(const sensor::Sensor *sensor) const;
  bool refuse_cat_(const char *why);
  void change_cat_(size_t cat, const std::string &name, float kg);
  void apply_cats_();
  void name_cat_sensors_();
  void restart_();
  void publish_cats_();
  void publish_minutely_();
  void save_();
  void write_();

  sensor::Sensor *scale_{nullptr};
  time::RealTimeClock *clock_{nullptr};
  std::array<CatSensors, MAX_CATS> cat_sensors_{};
  std::vector<const char *> first_cats_;
  VisitStore::PublishFn visit_sink_;

  // Weight in kg: as calibrated, the higher of the last few, and less the tare.
  float last_kg_{0};
  std::array<float, 5> window_{};
  uint8_t window_count_{0}, window_at_{0};
  float raw_kg_{NAN}, tared_kg_{NAN};
  float last_raw_kg_{0};

  SlowFlag vibrating_, cat_on_, active_;
  bool occupied_{false};
  BoxState shown_box_{BoxState::NORMAL};
  bool box_shown_{false};
  AnalyzerState shown_state_{AnalyzerState::EMPTY};

  // An event is being recorded.
  bool open_{false};
  uint32_t opened_ms_{0};
  int samples_{0};
  // The last event ended on the timeout with a cat still in the box. The visit
  // is counted already; the next event only adds waste.
  bool continues_{false};

  bool weighed_{false};      // by judge_totals_, since this start
  bool in_at_start_{false};  // something as heavy as a cat was, before that
  // Unknown after a power cut, until then.
  float waste_g_{NAN}, visits_{NAN}, litter_kg_{NAN};

  // The cats as asked for; the ones in use follow between visits.
  std::array<CatName, MAX_CATS> wanted_names_{};
  std::array<float, MAX_CATS> wanted_weights_{};  // kg, only of a place that changes
  std::array<bool, MAX_CATS> renamed_{};          // the wanted name is for the same cat
  bool cats_wanted_{false};
  bool restart_wanted_{false};
  uint32_t restart_wanted_ms_{0};
  const char *cat_error_{""};

  enum class Step : uint8_t { NONE, TARE, WEIGHT } step_{Step::NONE};
  uint32_t step_ms_{0};
  float step_known_kg_{0};
  AveragedReading averaged_;
  float calibration_tare_new_{NAN};  // counts, until the second step
  float calibration_tare_spread_{0};
  const char *calibration_error_{""};

  VisitSummary visit_summary_;
  MaintenanceSummary maintenance_summary_;
  uint32_t summary_visit_ms_{0}, summary_maintenance_ms_{0};  // when, for those not dated yet

  Kept<std::array<CatName, MAX_CATS>> cat_names_{0x0ca75001};
  Kept<Totals> totals_{0x0ca75003};
  Kept<LastVisit> last_visit_{0x0ca75004};
  uint32_t visit_ms_{0}, missed_ms_{0};  // when, for those not dated yet; 0 if before this start
  Kept<std::array<float, MAX_CATS>> cat_weights_{0x1c784294};  // kg
  Kept<std::array<int, MAX_CATS>> daily_visits_{0x9bc0313c};
  Kept<std::array<int, MAX_CATS>> daily_pees_{0x3757c16d};
  Kept<std::array<int, MAX_CATS>> daily_poops_{0xd73cee11};
  Kept<int> daily_day_{0x367c45bf};  // year * 1000 + day of year
  Kept<int> wobble_level_{0xa524a684};
  Kept<int> wobble_clean_run_{0x64c8fcb5};
  Kept<time_t> litter_changed_{0x88367f4d};
  Kept<float> tare_{0x4689a7c0};            // kg, set at the end of an event
  // kg above the tare that a start already found. The next event of 10 s or more
  // counts it as waste.
  Kept<float> found_{0x0ca75005};
  Kept<float> auto_tare_{0x69e7936a};       // kg, follows the idle scale
  Kept<time_t> calibrated_at_{0x57e0ee1e};
  Kept<float> calibration_tare_{0xacd3505d};              // counts
  Kept<float> calibration_coefficient_{0x0464cb1a, 1.0f};  // counts per kg
};

}  // namespace esphome::litterbox
