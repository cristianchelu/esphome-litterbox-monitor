#include "litterbox.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifndef ESPHOME_PROJECT_NAME
#define ESPHOME_PROJECT_NAME "CristianChelu.LitterboxMonitor"
#define ESPHOME_PROJECT_VERSION "component"
#endif

namespace esphome::litterbox {

static const char *const TAG = "litterbox";

static constexpr uint32_t CALIBRATION_STEP_MS = 15 * 1000;
static constexpr uint32_t CALIBRATION_ZERO_MS = 15 * 60 * 1000;

// ---------------------------------------------------------------------------
// Settings and buttons

void Setting::setup() {
  float value;
  this->pref_ = this->make_entity_preference<float>();
  if (!this->pref_.load(&value)) value = this->first_;
  this->publish_state(value);
}

void Setting::control(float value) {
  this->publish_state(value);
  this->pref_.save(&value);
}

void ActionButton::press_action() {
  switch (this->action_) {
    case ButtonAction::RESET_CLEAN: return this->box_->reset_clean();
    case ButtonAction::RESET_DEEP_CLEAN: return this->box_->reset_deep_clean();
    case ButtonAction::CALIBRATE: return this->box_->calibrate_next();
  }
}

// ---------------------------------------------------------------------------
// Life cycle

void Litterbox::setup() {
  this->cat_weights_.load();
  this->daily_visits_.load();
  this->daily_pees_.load();
  this->daily_poops_.load();
  this->daily_day_.load();
  this->wobble_level_.load();
  this->wobble_clean_run_.load();
  this->litter_changed_.load();
  this->tare_.load();
  this->auto_tare_.load();
  this->found_.load();
  this->calibrated_at_.load();
  this->calibration_tare_.load();
  this->calibration_coefficient_.load();
  this->load_cats_();

  this->vibrating_.set_delays(0, this->vibration_off_delay_ * 1000);
  this->cat_on_.set_delays(2000, 0);
  this->active_.set_delays(0, this->activity_off_delay_ * 1000);

  this->configure_box_();
  this->empty_box_weight_->add_on_state_callback([this](float) { this->configure_box_(); });

  // No event is open, so the analyzer is at "empty" by definition.
  this->state_machine_->publish_state("empty");
  this->occupancy_->publish_state(false);
  this->base_stability_->publish_state(this->wobble_level_.value >= WobbleMeter::FULL);
  this->publish_cats_();
  this->load_totals_();
  this->load_last_visit_();
  this->publish_minutely_();

  // The journal's own task is the only thing that ever hands out a record.
  get_visit_store().setup("visits", this->visit_sink_);

  this->clock_->add_on_time_sync_callback([this]() {
    // Catch up on a midnight missed while powered off or without a clock.
    this->roll_daily_counters_();
    this->date_last_visit_();
    // The countdown is unknown until the clock is valid; don't wait a minute more.
    this->publish_minutely_();
  });
  this->scale_->add_on_state_callback([this](float counts) { this->on_counts_(counts); });

  // The journal keeps pace with the visit: whole 2 KB chunks of samples go to
  // flash as they fill (every ~100 s), so end_event_ has almost nothing left to
  // write, and the buffer learns how far back it can read from flash instead
  // of RAM. Between visits the sectors ahead are kept blank.
  this->set_interval("journal", 20, []() {
    VisitStore &store = get_visit_store();
    WeightBuffer &buf = get_weight_buf();
    store.step(8 + 2 * buf.count());
    buf.set_backing(store.samples_on_flash(), store.samples_written());
  });
  this->set_interval("second", 1000, [this]() {
    this->roll_daily_counters_();
    this->save_();
  });
  this->set_interval("minute", 60000, [this]() { this->publish_minutely_(); });
}

void Litterbox::loop() {
  const uint32_t now = millis();
  this->vibration_edge_(this->vibrating_.poll(now));
  this->cat_on_.poll(now);
  if (this->cat_on_.known()) this->cat_event_->publish_state(this->cat_on_.on());

  // The quiet that has run out comes first: movement in the same instant is
  // the next event, not more of this one.
  this->activity_edge_(this->active_.poll(now));
  this->activity_edge_(this->active_.set(this->cat_on_.on() || this->vibrating_.on() || this->occupied_, now));

  this->poll_calibration_();

  if (this->cats_wanted_ && !this->open_) this->apply_cats_();
  // A few seconds late, so that several cats in a row take one restart. Not
  // between the two steps of a calibration: the first would be lost, and the
  // second taken for it.
  if (this->restart_wanted_ && !this->open_ && !this->calibration_tared() && this->step_ == Step::NONE &&
      now - this->restart_wanted_ms_ >= 3000)
    this->restart_();
}

bool Litterbox::in_use() const {
  // Activity counts by itself: a cat that is in when the box starts opens no
  // event. Unknown for the first few seconds, until the scale has been looked at.
  return this->open_ || !this->active_.known() || this->active_.on() || this->step_ != Step::NONE ||
         this->calibration_tared() || this->cats_wanted_ || this->restart_wanted_;
}

void Litterbox::dump_config() {
  ESP_LOGCONFIG(TAG, "Litter box: calibration %.2f counts/kg, zero at %.0f counts",
                this->calibration_coefficient_.value, this->calibration_tare_.value);
  for (size_t i = 0; i < MAX_CATS; i++)
    if (*this->cat_name(i)) {
      ESP_LOGCONFIG(TAG, "  Cat %u: %s, %.2f kg", (unsigned) i + 1, this->cat_name(i), this->cat_weight(i));
    }
}

void Litterbox::save_() {
  // Before the tare: a new tare with the old waste would look like nothing
  // happened. ESPHome writes in the order things were first saved since its last
  // write, so whatever moves the tare must also write_() at once.
  if (!this->totals_.value.in_doubt)
    this->totals_.value = {this->waste_g_, this->visits_, this->litter_kg_};
  this->last_visit_.save();
  this->totals_.save();
  this->cat_names_.save();
  this->cat_weights_.save();
  this->daily_visits_.save();
  this->daily_pees_.save();
  this->daily_poops_.save();
  this->daily_day_.save();
  this->wobble_level_.save();
  this->wobble_clean_run_.save();
  this->litter_changed_.save();
  this->tare_.save();
  this->auto_tare_.save();
  this->found_.save();
  this->calibrated_at_.save();
  this->calibration_tare_.save();
  this->calibration_coefficient_.save();
}

/** With the box off the board, what comes back may be another filling: as after a power cut. */
void Litterbox::on_shutdown() {
  this->save_();
  if (!get_box_monitor().absent()) return;
  this->totals_.value.in_doubt = 1;
  this->totals_.save();
}

/** Into flash now: a crash loses what waits there for ESPHome's next write, up to a minute. */
void Litterbox::write_() {
  global_preferences->sync();  // what was waiting would go first, see save_
  this->save_();
  global_preferences->sync();
}

// ---------------------------------------------------------------------------
// One reading

void Litterbox::on_counts_(float counts) {
  if (this->step_ != Step::NONE) {
    this->averaged_.add(counts);
    bool zero_spoilt;
    this->calibration_step_(zero_spoilt);
  }
  // Whatever ran out before this reading did so without it.
  this->vibration_edge_(this->vibrating_.poll(millis()));
  this->cat_on_.poll(millis());
  const float kg = (counts - this->calibration_tare_.value) / this->calibration_coefficient_.value;
  if (!(kg <= 40.0f && kg >= -20.0f)) return;
  const bool spike = !(fabsf(kg - this->last_kg_) < this->spike_threshold_);
  this->last_kg_ = kg;
  if (spike) return;

  this->track_box_(kg);
  if (this->open_) this->record_(kg);
  // The 10 Hz stream only while something is going on.
  if (this->active_.on())
    this->unfiltered_weight_->publish_state(kg - this->tare_.value - this->auto_tare_.value);

  this->window_[this->window_at_] = kg;
  this->window_at_ = (this->window_at_ + 1) % this->window_.size();
  if (this->window_count_ < this->window_.size()) this->window_count_++;
  std::array<float, 5> sorted = this->window_;
  std::sort(sorted.begin(), sorted.begin() + this->window_count_);
  this->on_level_(sorted[static_cast<size_t>(ceilf(this->window_count_ * 0.9f)) - 1]);
}

/** On the absolute weight, at all times: is the box on the board at all? */
void Litterbox::track_box_(float kg) {
  BoxMonitor &monitor = get_box_monitor();
  monitor.process(kg * 1000.0f);
  // Once at startup as well as on change, but not before the window is full: a
  // second of unknown beats a second of a normal that may be wrong.
  if (!monitor.ready() || (this->box_shown_ && monitor.state() == this->shown_box_)) return;
  this->box_state_->publish_state(box_state_str(monitor.state()));
  this->shown_box_ = monitor.state();
  this->box_shown_ = true;
}

void Litterbox::record_(float kg) {
  const float tared_g = (kg - this->tare_.value - this->auto_tare_.value) * 1000.0f;
  // The buffer is the record of the visit, so the state machine runs on what
  // the buffer holds (1 g, or 0.1 g while occupied), not on the raw float.
  // Replaying the buffer then reproduces it.
  get_visit_recorder().sample(this->samples_, millis());
  const float seen_g = get_weight_buf().push(tared_g);
  get_analyzer().process_sample(seen_g, this->samples_);
  const AnalyzerState state = get_analyzer().current_state();
  if (state != this->shown_state_) {
    this->state_machine_->publish_state(analyzer_state_str(state));
    this->shown_state_ = state;
  }
  this->samples_++;

  // Fresh litter sitting dead still doesn't need to wait out the timeout, which
  // only runs because the added mass keeps the box occupied.
  if (get_box_monitor().settled()) this->end_event_();
}

/** `kg` is the steadier weight: the 0.9 quantile of the last five. */
void Litterbox::on_level_(float kg) {
  this->raw_kg_ = kg;
  this->raw_weight_->publish_state(kg);
  const float tared = kg - this->tare_.value - this->auto_tare_.value;
  this->tared_kg_ = fabsf(tared) < 0.001f ? 0.0f : tared;
  this->tared_weight_->publish_state(this->tared_kg_);

  this->occupied_ = this->tared_kg_ >= (this->occupied_ ? 0.6f : 0.9f);
  this->occupancy_->publish_state(this->occupied_);
  if (this->occupied_ && !this->weighed_ && !this->in_at_start_) {
    this->in_at_start_ = true;
    this->missed_visit_();
    this->write_();  // another start before it is weighed has to know too
  }
  bool known_cat = false;
  for (float cat : this->cat_weights_.value)
    known_cat |= cat != 0.0f && fabsf(this->tared_kg_ - cat) / cat < match_tolerance();
  this->set_cat_detected_(known_cat);

  // Follow the idle scale: temperature, drying litter.
  if (fabsf(this->tared_kg_) < 0.005f && !this->active_.on()) {
    this->auto_tare_.value += this->tared_kg_;
    if (this->weighed_) this->found_.value = 0;  // before that, judge_totals_ needs it
  }

  this->vibration_edge_(this->vibrating_.set(!(fabsf(kg - this->last_raw_kg_) < this->vibration_threshold_), millis()));
  this->last_raw_kg_ = kg;
}

void Litterbox::vibration_edge_(Edge edge) {
  if (this->vibrating_.known()) this->vibration_->publish_state(this->vibrating_.on());
  if (edge == Edge::ON) this->cancel_timeout("event_timeout");
  if (edge == Edge::OFF)
    this->set_timeout("event_timeout", this->event_timeout_ * 1000, [this]() {
      ESP_LOGI(TAG, "Event timeout after %d s of inactivity", this->event_timeout_);
      this->end_event_();
    });
}

void Litterbox::activity_edge_(Edge edge) {
  if (this->active_.known()) this->activity_->publish_state(this->active_.on());
  if (edge == Edge::ON) this->begin_event_();
  if (edge == Edge::OFF) this->end_event_();
}

void Litterbox::set_cat_detected_(bool on) {
  this->cat_on_.set(on, millis());
  if (this->cat_on_.known()) this->cat_event_->publish_state(this->cat_on_.on());
}

// ---------------------------------------------------------------------------
// The event

/** Activity just began, or the last event closed while the scale was still busy. */
void Litterbox::begin_event_() {
  if (this->open_) return;
  this->open_ = true;
  this->opened_ms_ = millis();
  this->samples_ = 0;
  WeightBuffer &buf = get_weight_buf();
  get_analyzer().init(this->cat_weights_.value.data(), SA_MAX_CATS);
  buf.reset();
  get_analyzer().attach_buffer(&buf);
  get_visit_recorder().begin(this->opened_ms_);
  // The journal entry this visit is written into as it happens, straight out
  // of the buffer's ring.
  if (!get_visit_store().open([](uint32_t off, uint32_t *avail) { return get_weight_buf().frame_bytes(off, avail); }))
    ESP_LOGW(TAG, "No journal entry: a visit longer than %d s will not be analysed", SA_RING / 10);
  get_box_monitor().begin_event((this->tare_.value + this->auto_tare_.value) * 1000.0f);
}

/**
 * Score the visit, work out what happened to the box, then tare. Runs when
 * activity drops, on the inactivity timeout, and when fresh litter has settled.
 * Order matters: everything is judged against the old tare, and the tare moves
 * last, if at all.
 */
void Litterbox::end_event_() {
  this->judge_totals_();
  this->cancel_timeout("event_timeout");
  if (this->open_) {
    this->open_ = false;
    const auto now = this->clock_->now();
    const int duration = (millis() - this->opened_ms_) / 1000;
    const bool long_enough = duration >= 10 && this->samples_ >= 100;
    // Where the scale sits now, relative to the start of the event.
    const float end_kg = this->tared_kg_;
    // A cat was already scored in the event this one continues.
    const bool continued = this->continues_;
    const BlobConfig cfg = this->blob_config_();

    const StateResult *visit = this->analyze_(duration, this->samples_, long_enough, get_weight_buf().complete());
    const bool cat_event = visit != nullptr && visit->detected_cat >= 0;
    this->state_machine_->publish_state("empty");
    this->shown_state_ = AnalyzerState::EMPTY;

    // Judged on the absolute level. A continued event is a cat leaving, never a scoop.
    const BoxEvent &box = get_box_monitor().finalize(duration, cat_event || continued);
    const float zero_g = box.zero_valid ? box.zero_error_g : 0.0f;
    const float zero_kg = zero_g / 1000.0f;
    ESP_LOGI(TAG, "Event: %s level=%.0fg added=%.0fg box=%.0fg zero=%.0fg%s absent=%d", box_event_str(box.kind),
             box.level_g, box.litter_added_g, box.box_measured_g, zero_g, box.zero_valid ? "" : " (unchecked)",
             (int) box.absent);

    // Maintenance outranks the visit: a bag that happens to weigh what a cat
    // does matches the cat by weight, but it went inert, and that is the
    // stronger evidence.
    if (visit != nullptr && box.kind == BoxEventKind::NONE)
      this->score_visit_(*visit, duration, continued, cfg);
    else if (cat_event)
      ESP_LOGI(TAG, "Cat match dropped: the event was a %s", box_event_str(box.kind));
    this->score_box_(box, (box.level_g - zero_g) / 1000.0f, zero_g);
    const bool cat_inside = box.kind == BoxEventKind::NONE && this->score_waste_(long_enough, continued, end_kg);

    // Not any event that isn't maintenance: a scoop too short to be seen as one
    // is what a late scoop is reported for. Without a verdict it may have been a cat.
    if (box.kind == BoxEventKind::NONE && long_enough &&
        (cat_event || continued || visit == nullptr || end_kg > 0.005f)) {
      this->last_visit_.value.at = UNDATED;
      this->visit_ms_ = millis();
      if (!continued) {  // which is only the same cat leaving
        VisitSummary summary{.at = UNDATED, .duration_s = duration};
        if (cat_event) summary.cat = this->cat_names_.value[visit->detected_cat];
        summary.type = elimination_type_str(visit ? visit->elimination_type : EliminationType::UNKNOWN);
        this->visit_summary_ = summary;
        this->summary_visit_ms_ = this->visit_ms_;
      }
      this->date_last_visit_();
    }
    if (box.kind != BoxEventKind::NONE) {
      const bool added = box.kind == BoxEventKind::TOP_UP || box.kind == BoxEventKind::DEEP_CLEAN;
      this->maintenance_summary_ = {UNDATED, box_event_str(box.kind), added ? box.litter_added_g : NAN};
      this->summary_maintenance_ms_ = millis();
      this->date_last_visit_();
    }

    // The bare board is the reference the calibration was taken on. Whatever it
    // reads now is drift; fold it into the calibration so absolute readings
    // stay honest across seasons.
    if (box.zero_valid) {
      this->calibration_tare_.value += zero_kg * this->calibration_coefficient_.value;
      this->zero_drift_->publish_state(zero_g);
    }
    if (box.absent) {
      // Whatever comes back is judged against the level before the lift, so a
      // scoop split across two events keeps its delta.
      this->tare_.value -= zero_kg;
      this->continues_ = false;
    } else if (cat_inside) {
      this->continues_ = true;
    } else {
      this->tare_.value = this->raw_kg_ - zero_kg;
      this->auto_tare_.value = 0;
      this->found_.value = 0;
      this->continues_ = false;
    }

    this->set_cat_detected_(false);
    if (box.kind != BoxEventKind::NONE) this->maintenance_->trigger(box_event_str(box.kind));

    BlobEnd end;
    end.clock_valid = now.is_valid();
    end.id = end.clock_valid ? now.timestamp - duration : 0;
    end.ended = now.timestamp;
    end.duration_s = duration;
    end.samples = this->samples_;
    end.long_enough = long_enough;
    end.continued = continued;
    end.visit = visit;
    end.box = &box;
    end.project = ESPHOME_PROJECT_NAME;
    end.version = ESPHOME_PROJECT_VERSION;
    this->journal_(end, cfg);
    this->write_();
  }
  // Closed by the timeout or by settled litter: the scale is still busy.
  if (this->active_.on()) this->begin_event_();
}

/** The verdict; null for an event too short, or one whose samples are gone. */
const StateResult *Litterbox::analyze_(int duration, int samples, bool long_enough, bool complete) {
  if (!long_enough) {
    ESP_LOGD(TAG, "Short event skipped: %d s, %d samples", duration, samples);
    return nullptr;
  }
  if (!complete) {
    // Refuse rather than guess. Waste, taring and the visit count still run.
    ESP_LOGE(TAG, "Visit not analysed: %d samples, only the last %d still readable", get_weight_buf().count(),
             SA_RING);
    return nullptr;
  }
  const StateResult &r = get_analyzer().finalize(get_weight_buf(), this->cat_weights_.value.data(), SA_MAX_CATS,
                                                 this->classification_threshold_->state);
  ESP_LOGI(TAG, "Visit: cat=%.0fg waste=%.0fg type=%s cat_idx=%d periods=%d dur=%ds", r.cat_weight, r.waste_weight,
           elimination_type_str(r.elimination_type), r.detected_cat, r.period_count, duration);
  return &r;
}

void Litterbox::score_visit_(const StateResult &visit, int duration, bool continued, const BlobConfig &cfg) {
  this->elimination_type_->publish_state(elimination_type_str(visit.elimination_type));
  this->event_duration_->publish_state(duration);
  for (int i = 0; i < visit.period_count; i++) {
    if (visit.periods[i].state == AnalyzerState::ELIMINATING && visit.periods[i].std_dev >= 0.0f) {
      this->elimination_std_dev_->publish_state(visit.periods[i].std_dev);
      break;
    }
  }

  // Judged against the weights the visit started with. A continued event is
  // only a cat leaving, too little to go by.
  const VisitWobble wobble = score_wobble(get_weight_buf());
  if (!continued && !std::isnan(wobble.wobble_g)) {
    const float heaviest_g = *std::max_element(cfg.cat_weights_kg, cfg.cat_weights_kg + SA_MAX_CATS) * 1000.0f;
    WobbleMeter meter = {this->wobble_level_.value, this->wobble_clean_run_.value};
    meter.add(wobble.wobble_g > this->wobble_threshold_, wobble_cat_surely_in(visit, wobble.load_g, heaviest_g));
    this->wobble_level_.value = meter.level;
    this->wobble_clean_run_.value = meter.clean_run;
    this->scale_wobble_->publish_state(wobble.wobble_g);
    this->base_stability_->publish_state(meter.full());
  }
  if (visit.detected_cat >= 0) this->score_cat_(visit, continued);
}

void Litterbox::score_cat_(const StateResult &visit, bool continued) {
  const int cat = visit.detected_cat;
  if (get_analyzer().weight_fits(cat, visit.cat_weight)) {
    this->cat_weights_.value[cat] = visit.cat_weight / 1000.0f;
  } else if (visit.cat_weight > 0.0f) {
    ESP_LOGW(TAG, "Cat %d not updated: %.2f kg can't be the same cat", cat + 1, visit.cat_weight / 1000.0f);
  }
  if (!continued) {
    const bool both = visit.elimination_type == EliminationType::BOTH;
    this->daily_visits_.value[cat]++;
    if (both || visit.elimination_type == EliminationType::URINATION) this->daily_pees_.value[cat]++;
    if (both || visit.elimination_type == EliminationType::DEFECATION) this->daily_poops_.value[cat]++;
  }
  this->publish_cats_();
}

void Litterbox::score_box_(const BoxEvent &box, float level_kg, float zero_g) {
  if (box.kind != BoxEventKind::DEEP_CLEAN && box.kind != BoxEventKind::TOP_UP && box.kind != BoxEventKind::SCOOP)
    return;
  this->set_litter_(level_kg - this->empty_box_weight_->state / 1000.0f);
  if (box.kind != BoxEventKind::SCOOP) this->litter_added_->publish_state(box.litter_added_g);
  // A top-up empties nothing, unless it was scooped out in the same go.
  if (box.kind != BoxEventKind::TOP_UP || box.scooped) {
    this->set_waste_(0);
    this->set_visits_(0);
  }
  if (box.kind == BoxEventKind::TOP_UP && box.scooped) this->maintenance_->trigger("scoop");
  if (box.kind == BoxEventKind::DEEP_CLEAN) {
    this->measured_box_weight_->publish_state(box.box_measured_g - zero_g);
    this->stamp_deep_clean_();
  }
}

/**
 * A visit ends with whatever the cat left behind on the scale. Unless the cat
 * is the thing still on it: the timeout fires when a cat sits dead still, and
 * taring then would bake its weight into the litter. True holds the tare and
 * lets the next event (the cat leaving) add the waste. Once only: something
 * that holds this still through two timeouts is not a cat.
 */
bool Litterbox::score_waste_(bool long_enough, bool continued, float end_kg) {
  if (!long_enough) return false;
  float lightest = 0.0f;
  for (float w : this->cat_weights_.value)
    if (w > 0.0f && (lightest == 0.0f || w < lightest)) lightest = w;
  const bool heavy = lightest > 0.0f && end_kg > 0.5f * lightest;
  if (heavy && !continued && this->active_.on()) {
    ESP_LOGI(TAG, "%.2f kg still on the scale, waiting for it to leave", end_kg);
    return true;
  }
  if (heavy) {
    ESP_LOGW(TAG, "%.2f kg sat through two timeouts; taring without counting waste", end_kg);
    return false;
  }
  if (end_kg > 0.0f) this->set_waste_(this->waste_g_ + end_kg * 1000.0f);
  if (!continued) this->set_visits_(this->visits_ + 1);
  return false;
}

/**
 * Finish the visit's journal entry: the last samples still in RAM, then the
 * trailer, then the headers. Whoever takes the records gets it from there;
 * nothing here waits for the network. Without an entry there is no record: the
 * early samples of anything longer than the ring are gone.
 */
void Litterbox::journal_(const BlobEnd &end, const BlobConfig &cfg) {
  VisitStore &store = get_visit_store();
  WeightBuffer &buf = get_weight_buf();
  uint8_t header[8];
  VisitRecorder::header(header, buf.count());
  const bool done = store.drain(8 + 2 * buf.count()) &&
                    get_visit_recorder().write_trailer(
                        buf, end, cfg, [&store](const char *d, size_t n) { return store.append(d, n); }) > 0 &&
                    store.close(header);
  if (!done) ESP_LOGW(TAG, "Visit %lld not recorded: no journal entry", (long long) end.id);
}

/** What the analysis runs under, for the record. */
BlobConfig Litterbox::blob_config_() const {
  BlobConfig cfg{};
  // The weights the visit started with: set_cat_weight may have changed them since.
  for (int i = 0; i < SA_MAX_CATS; i++) {
    cfg.cat_weights_kg[i] = get_analyzer().known_weight_g(i) / 1000.0f;
    cfg.cat_names[i] = this->cat_names_.value[i].data();
  }
  cfg.sd_threshold_g = this->classification_threshold_->state;
  cfg.tare_kg = this->tare_.value;
  cfg.auto_tare_kg = this->auto_tare_.value;
  cfg.spike_threshold_kg = this->spike_threshold_;
  cfg.vibration_threshold_kg = this->vibration_threshold_;
  cfg.activity_off_s = this->activity_off_delay_;
  cfg.event_timeout_s = this->event_timeout_;
  cfg.box = get_box_monitor().config();
  return cfg;
}

// ---------------------------------------------------------------------------
// Waste, visits and litter across a restart

void Litterbox::load_totals_() {
  if (!this->totals_.load()) return;
  if (came_straight_back(esp_reset_reason()) && !this->totals_.value.in_doubt) return this->restore_totals_();
  this->totals_.value.in_doubt = 1;
  this->totals_.save();
  global_preferences->sync();
}

void Litterbox::restore_totals_() {
  const Totals kept = this->totals_.value;
  if (!std::isnan(kept.waste_g)) this->set_waste_(kept.waste_g);
  if (!std::isnan(kept.visits)) this->set_visits_(kept.visits);
  if (!std::isnan(kept.litter_kg)) this->set_litter_(kept.litter_kg);
}

/**
 * Once after every start, when the scale is quiet and before the tare moves:
 * whatever went on as the box started opened no event. Lighter is unknown, not
 * a scoop: the level can sink that much by itself. Heavier is unknown only after
 * a power cut; otherwise it is a visit's waste, and is added with the next
 * event of 10 s or more.
 */
void Litterbox::judge_totals_() {
  if (this->weighed_ || std::isnan(this->raw_kg_) || get_box_monitor().absent()) return;
  this->weighed_ = true;
  const bool in_doubt = this->totals_.value.in_doubt;
  this->totals_.value.in_doubt = 0;
  const float above_kg = this->raw_kg_ - this->tare_.value - this->auto_tare_.value;
  const float moved_g = (above_kg - this->found_.value) * 1000.0f;
  const bool same = fabsf(moved_g) <= -this->min_clean_event_weight_;
  const bool known = same || (moved_g > 0 && !in_doubt);
  ESP_LOGI(TAG, "Box %+.0f g since before the start: waste, visits and litter %s", moved_g,
           known ? "are as before" : "unknown until it is cleaned");
  if (!known) {
    this->set_waste_(NAN);
    this->set_visits_(NAN);
    this->set_litter_(NAN);
    // What comes next is judged from here. With something on it, the event does that.
    if (!this->open_ && !this->active_.on()) {
      this->tare_.value = this->raw_kg_;
      this->auto_tare_.value = 0;
      this->found_.value = 0;
    }
  } else if (in_doubt) {
    this->restore_totals_();
  }
  if (known && !same && !this->active_.on()) this->found_.value = above_kg;
  if (!same || this->in_at_start_) this->missed_visit_();
  this->publish_minutely_();
  this->write_();
}

void Litterbox::load_last_visit_() {
  // Nothing kept: a new box, or a build that didn't keep it.
  if (!this->last_visit_.load()) this->last_visit_.value.missed_to = UNDATED;
  this->date_last_visit_();
}

/** A cat may have been in until now, unseen. */
void Litterbox::missed_visit_() {
  this->last_visit_.value.missed_to = UNDATED;
  this->missed_ms_ = millis();
  this->date_last_visit_();
}

void Litterbox::date_last_visit_() {
  const auto now = this->clock_->now();
  if (!now.is_valid()) return;
  date(this->last_visit_.value.at, this->visit_ms_, millis(), now.timestamp);
  date(this->last_visit_.value.missed_to, this->missed_ms_, millis(), now.timestamp);
  date(this->visit_summary_.at, this->summary_visit_ms_, millis(), now.timestamp);
  date(this->maintenance_summary_.at, this->summary_maintenance_ms_, millis(), now.timestamp);
}

bool Litterbox::cat_in_since(time_t at) const {
  const LastVisit &last = this->last_visit_.value;
  return !this->weighed_ || last.at == UNDATED || last.missed_to == UNDATED || last.at >= at ||
         last.missed_to >= at;
}

// ---------------------------------------------------------------------------
// The cats

/** Negative would make every reading match the cat; grams would make none. */
static bool is_cat_weight(float kg) { return kg >= 0.0f && kg <= 20.0f; }
static constexpr const char *BAD_WEIGHT = "The weight must be 0-20 kg (0: not known)";

static std::string trimmed(const std::string &name) {
  const size_t first = name.find_first_not_of(' ');
  return first == std::string::npos ? "" : name.substr(first, name.find_last_not_of(' ') - first + 1);
}

/** Whether the cat in `place` can go by this name; -1 for one that has no place yet. */
bool Litterbox::can_be_called_(const std::string &cat, int place) {
  if (cat.empty()) return this->refuse_cat_("A cat needs a name");
  if (cat.size() >= CatName{}.size()) return this->refuse_cat_("The name is too long: 23 bytes at most");
  // It goes into the visit records and MQTT topics as it is.
  for (unsigned char c : cat)
    if (c < 0x20 || c == 0x7f || strchr("\"\\/+#", c) != nullptr)
      return this->refuse_cat_("The name can't have quotes, line breaks or any of \\ / + #");
  const int same = this->find_cat_(cat);
  if (same >= 0 && same != place) return this->refuse_cat_("There is a cat with that name already");
  // A cat called Raw would have the scale's Raw Weight.
  char buf[ENTITY_NAME_BUF_SIZE];
  for (sensor::Sensor *other : App.get_sensors())
    for (const CatSensor *own : this->cat_sensors_[0].all())
      if (str_equals_case_insensitive(other->get_name_to(buf).str(), cat + " " + own->what()) &&
          !this->is_cat_sensor_(other))
        return this->refuse_cat_("One of the box's own sensors goes by that name");
  return true;
}

bool Litterbox::add_cat(const std::string &name, float kg) {
  const std::string cat = trimmed(name);
  if (!this->can_be_called_(cat, -1)) return false;
  if (!is_cat_weight(kg)) return this->refuse_cat_(BAD_WEIGHT);
  const int place = this->find_cat_("");
  if (place < 0) return this->refuse_cat_("The box knows 5 cats already; remove one first");
  this->change_cat_(place, cat, kg);
  // Back before it was gone: the same cat, but maybe weighed anew.
  if (!this->cat_changes_(place) && kg > 0.0f) this->cat_weights_.value[place] = kg;
  return true;
}

bool Litterbox::remove_cat(const std::string &name) {
  const int cat = name.empty() ? -1 : this->find_cat_(name);
  if (cat < 0) return this->refuse_cat_("There is no cat with that name");
  this->change_cat_(cat, "", 0);
  return true;
}

bool Litterbox::rename_cat(const std::string &name, const std::string &new_name) {
  const int cat = name.empty() ? -1 : this->find_cat_(name);
  if (cat < 0) return this->refuse_cat_("There is no cat with that name");
  const std::string wanted = trimmed(new_name);
  if (!this->can_be_called_(wanted, cat)) return false;
  // One that is still to be added is just added under the new name.
  const bool renamed = !this->cat_changes_(cat);
  this->change_cat_(cat, wanted, this->cat_weight(cat));
  this->renamed_[cat] = renamed;
  return true;
}

bool Litterbox::set_cat_weight(int cat, float kg) {
  if (cat < 0 || cat >= (int) MAX_CATS || !*this->cat_name(cat))
    return this->refuse_cat_("There is no cat with that number");
  if (!is_cat_weight(kg)) return this->refuse_cat_(BAD_WEIGHT);
  this->cat_error_ = "";
  if (this->cat_changes_(cat)) {
    this->wanted_weights_[cat] = kg;
    return true;
  }
  this->cat_weights_.value[cat] = kg;
  this->publish_cats_();
  return true;
}

bool Litterbox::refuse_cat_(const char *why) {
  ESP_LOGW(TAG, "Cats not changed: %s", why);
  this->cat_error_ = why;
  return false;
}

/** Its place, or -1. Looking for "" finds the first place free. */
int Litterbox::find_cat_(const std::string &name) const {
  for (size_t i = 0; i < MAX_CATS; i++)
    if (str_equals_case_insensitive(this->cat_name(i), name)) return i;
  return -1;
}

void Litterbox::change_cat_(size_t cat, const std::string &name, float kg) {
  this->cat_error_ = "";
  this->wanted_names_[cat] = {};
  std::copy(name.begin(), name.end(), this->wanted_names_[cat].begin());
  this->wanted_weights_[cat] = kg;
  this->renamed_[cat] = false;
  this->cats_wanted_ = true;
}

/** Only between visits: the verdict goes by the places the visit began with. */
void Litterbox::apply_cats_() {
  this->cats_wanted_ = false;
  bool changed = false;
  for (size_t i = 0; i < MAX_CATS; i++) {
    // Removed and added again before it got here: still the same cat.
    if (this->wanted_names_[i] == this->cat_names_.value[i]) continue;
    ESP_LOGI(TAG, "Cat %u: '%s' is now '%s'", (unsigned) i + 1, this->cat_names_.value[i].data(), this->cat_name(i));
    if (this->cat_changes_(i)) {
      this->cat_weights_.value[i] = this->wanted_weights_[i];
      this->daily_visits_.value[i] = this->daily_pees_.value[i] = this->daily_poops_.value[i] = 0;
    }
    this->cat_names_.value[i] = this->wanted_names_[i];
    changed = true;
  }
  this->renamed_ = {};
  if (!changed) return;
  this->save_();
#if defined(USE_API) || defined(USE_WEBSERVER)
  this->restart_wanted_ = true;
  this->restart_wanted_ms_ = millis();
#else
  this->name_cat_sensors_();  // nobody has seen them
  this->publish_cats_();
#endif
}

void Litterbox::restart_() {
  ESP_LOGI(TAG, "Restarting to show the new cats");
  this->save_();
  App.safe_reboot();
}

void Litterbox::load_cats_() {
  if (!this->cat_names_.load()) {
    for (size_t i = 0; i < MAX_CATS; i++) {
      char *name = this->cat_names_.value[i].data();
      if (i < this->first_cats_.size())
        strncpy(name, this->first_cats_[i], CatName{}.size() - 1);
      else if (this->cat_weights_.value[i] > 0.0f)  // from before cats had names here
        snprintf(name, CatName{}.size(), "Cat %u", (unsigned) i + 1);
    }
  }
  this->wanted_names_ = this->cat_names_.value;
  this->name_cat_sensors_();
}

void Litterbox::name_cat_sensors_() {
  for (size_t i = 0; i < MAX_CATS; i++)
    for (CatSensor *own : this->cat_sensors_[i].all()) own->belong_to(this->cat_names_.value[i].data());
}

bool Litterbox::is_cat_sensor_(const sensor::Sensor *sensor) const {
  for (const CatSensors &cat : this->cat_sensors_)
    for (const CatSensor *own : cat.all())
      if (own == sensor) return true;
  return false;
}

// ---------------------------------------------------------------------------
// What can be asked of it

void Litterbox::reset_clean() {
  if (std::isnan(this->raw_kg_)) {
    ESP_LOGW(TAG, "Not reset: the scale hasn't given a weight yet");
    return;
  }
  this->cancel_timeout("event_timeout");
  this->open_ = false;
  // Nothing to record, but the entry must be let go or the next visit can't open one.
  get_visit_store().discard();
  this->continues_ = false;
  this->set_cat_detected_(false);
  this->tare_.value = this->raw_kg_;
  this->auto_tare_.value = 0;
  this->found_.value = 0;
  this->weighed_ = true;
  this->totals_.value.in_doubt = 0;
  this->set_waste_(0);
  this->set_visits_(0);
  this->set_litter_(this->raw_kg_ - this->empty_box_weight_->state / 1000.0f);
  this->write_();
}

void Litterbox::reset_deep_clean(time_t at) { this->stamp_deep_clean_(at); }

void Litterbox::stamp_deep_clean_(time_t at) {
  const auto now = this->clock_->now();
  // An unsynced clock reads as seconds since boot; stamping that would put the
  // due date fifty years in the past.
  if (at != 0)
    this->litter_changed_.value = at;
  else if (now.is_valid())
    this->litter_changed_.value = now.timestamp;
  else
    ESP_LOGW(TAG, "Deep clean not stamped: clock not synced yet");
  this->publish_minutely_();
}

const char *Litterbox::calibration_state() const {
  switch (this->step_) {
    case Step::TARE: return "taring";
    case Step::WEIGHT: return "weighing";
    case Step::NONE: break;
  }
  return this->calibration_tared() ? "tared" : nullptr;
}

void Litterbox::calibrate_next() {
  if (this->calibration_tared())
    this->calibrate_weight(this->calibration_known_weight_->state / 1000.0f);
  else
    this->calibrate_tare();
}

void Litterbox::calibrate_tare() {
  if (this->step_ != Step::NONE) return;
  ESP_LOGI(TAG, "Calibration: waiting for a stable reading of the empty scale");
  this->calibration_tare_new_ = NAN;
  this->calibration_error_ = "";
  this->step_ = Step::TARE;
  this->step_ms_ = millis();
  this->averaged_.start();
}

void Litterbox::calibrate_weight(float known_kg) {
  if (this->step_ != Step::NONE) return;
  if (!this->calibration_tared() || !(known_kg > 0.0f)) {
    ESP_LOGE(TAG, "Calibration: tare first, and pass a known weight above 0 kg");
    return;
  }
  ESP_LOGI(TAG, "Calibration: waiting for a stable reading of %.3f kg", known_kg);
  this->calibration_error_ = "";
  this->step_ = Step::WEIGHT;
  this->step_ms_ = millis();
  this->step_known_kg_ = known_kg;
  this->averaged_.start();
}

/**
 * Tried after every reading. Finishes the step if the last 5 s will do; else
 * answers what is wrong with them, and whether it is the zero of the first step.
 */
const char *Litterbox::calibration_step_(bool &zero_spoilt) {
  zero_spoilt = false;
  if (!this->averaged_.ready()) return "Not enough readings came";
  const AveragedReading::Result now = this->averaged_.result();
  if (now.stuck) return "The scale gives the same reading all the time, or is at the end of its range";

  if (this->step_ == Step::TARE) {
    if (now.spread > this->calibration_noise_) return "The scale never stood still";
    this->set_calibration_zero_(now);
    return nullptr;
  }

  // Only now is a gram known, so both steps are judged in it. Without the weight
  // a gram is next to nothing, and the noise is far over the limit. A quarter of
  // vibration_threshold (5 g): with twice that the box would hardly ever rest.
  const float per_kg = (now.mean - this->calibration_tare_new_) / this->step_known_kg_;
  const float most = fabsf(per_kg) * this->vibration_threshold_ / 4;
  if (per_kg == 0.0f || now.spread > most) return "The weight made no clear difference, or never stood still";
  // The other way round than before, and by the old calibration the board is bare
  // now: the weight was on in the first step. That happens after a first step
  // that was lost unseen, so take this one for it.
  const float old_per_kg = this->calibration_coefficient_.value;
  if (this->calibration().valid() && (per_kg < 0) != (old_per_kg < 0) &&
      fabsf((now.mean - this->calibration_tare_.value) / old_per_kg) * 1000.0f < this->box_off_tolerance_) {
    this->calibration_error_ = "The board looks bare, so this counted as the first step: now put the weight on";
    ESP_LOGW(TAG, "Calibration: %s", this->calibration_error_);
    this->set_calibration_zero_(now);
    return nullptr;
  }
  if (this->calibration_tare_spread_ > most) {
    zero_spoilt = true;
    return "The bare board wasn't still enough";
  }
  this->step_ = Step::NONE;
  this->calibration_coefficient_.value = per_kg;
  this->calibration_tare_.value = this->calibration_tare_new_;
  this->calibration_tare_new_ = NAN;
  // What an open event has read of the bare board was by the old calibration.
  get_box_monitor().forget_zero();
  const auto time = this->clock_->now();
  this->calibrated_at_.value = time.is_valid() ? time.timestamp : 0;  // unknown beats 1970
  this->publish_minutely_();
  ESP_LOGI(TAG, "Calibrated: zero at %.2f counts, %.2f counts/kg, spread %.1f g", this->calibration_tare_.value,
           per_kg, now.spread / fabsf(per_kg) * 1000.0f);
  return nullptr;
}

/** The first step is done. The second has to come within CALIBRATION_ZERO_MS. */
void Litterbox::set_calibration_zero_(const AveragedReading::Result &reading) {
  this->step_ = Step::NONE;
  this->calibration_tare_new_ = reading.mean;
  this->calibration_tare_spread_ = reading.spread;
  ESP_LOGI(TAG, "Calibration: zero at %.0f counts, spread %.0f. Now put the known weight on", reading.mean,
           reading.spread);
}

/** Its time limits: for a step, and for a zero that waits for the known weight. */
void Litterbox::poll_calibration_() {
  // Not the loop's: a step can start after that, later in the same loop.
  const uint32_t now = millis();
  if (this->step_ != Step::NONE) {
    if (now - this->step_ms_ < CALIBRATION_STEP_MS) return;
    bool zero_spoilt;
    const char *problem = this->calibration_step_(zero_spoilt);
    if (problem == nullptr) return;
    if (zero_spoilt) this->calibration_tare_new_ = NAN;
    this->calibration_error_ = problem;
    this->step_ = Step::NONE;
    ESP_LOGE(TAG, "Calibration: %s. %s", problem,
             this->calibration_tared() ? "Try the known weight again." : "Start again with the bare board.");
  } else if (this->calibration_tared() && now - this->step_ms_ >= CALIBRATION_ZERO_MS) {
    this->calibration_tare_new_ = NAN;
    ESP_LOGW(TAG, "Calibration: no known weight came. Start again with the bare board.");
  }
}

// ---------------------------------------------------------------------------
// Settings, counters, entities

void Litterbox::configure_box_() {
  BoxConfig cfg;
  const float box_g = this->empty_box_weight_->state;
  cfg.box_g = std::isnan(box_g) ? 0.0f : box_g;
  cfg.off_tol_g = this->box_off_tolerance_;
  cfg.empty_tol_g = this->box_empty_tolerance_;
  cfg.lift_g = this->monitor_lift_threshold_;
  cfg.return_tol_g = this->lift_return_tolerance_;
  cfg.top_up_min_g = this->min_top_up_weight_;
  cfg.scoop_min_g = -this->min_clean_event_weight_;
  cfg.scoop_min_s = this->min_clean_event_duration_;
  cfg.settle_s = this->top_up_settle_time_;
  get_box_monitor().configure(cfg);
}

/** Zero the daily counters once the date has moved on. */
void Litterbox::roll_daily_counters_() {
  const auto now = this->clock_->now();
  if (!now.is_valid()) return;
  const int today = now.year * 1000 + now.day_of_year;
  if (today == this->daily_day_.value) return;
  // Unset, on the first boot: today's counts are today's.
  if (this->daily_day_.value != 0) {
    this->daily_visits_.value = {};
    this->daily_pees_.value = {};
    this->daily_poops_.value = {};
    this->publish_cats_();
  }
  this->daily_day_.value = today;
}

void Litterbox::set_waste_(float g) { this->waste_weight_->publish_state(this->waste_g_ = g); }
void Litterbox::set_visits_(float n) { this->visits_since_clean_->publish_state(this->visits_ = n); }
void Litterbox::set_litter_(float kg) { this->litter_remaining_->publish_state(this->litter_kg_ = kg); }

void Litterbox::publish_cats_() {
  for (size_t i = 0; i < MAX_CATS; i++) {
    if (!this->cat_names_.value[i][0]) continue;
    const CatSensors &cat = this->cat_sensors_[i];
    const float kg = this->cat_weights_.value[i];
    // 0 means "not set" everywhere else.
    cat.weight->publish_state(kg > 0.0f ? kg : NAN);
    cat.daily_visits->publish_state(this->daily_visits_.value[i]);
    cat.daily_pees->publish_state(this->daily_pees_.value[i]);
    cat.daily_poops->publish_state(this->daily_poops_.value[i]);
  }
}

time_t Litterbox::now() const {
  const ESPTime now = this->clock_->now();
  return now.is_valid() ? now.timestamp : 0;
}

BoxStatus Litterbox::status() const {
  BoxStatus s{};
  s.waste_g = this->waste_g_;
  s.visits_since_clean = this->visits_;
  s.litter_kg = this->litter_kg_;
  s.box_g = this->empty_box_weight_->state;
  s.litter_full_kg = this->full_litter_weight_->state;
  s.deep_clean_days = this->litter_change_interval_->state;
  s.classification_g = this->classification_threshold_->state;
  if (this->litter_changed_.value != 0)
    s.deep_clean_due = this->litter_changed_.value + (time_t) (s.deep_clean_days * 86400.0f);
  s.scale_kg = this->raw_kg_;
  s.tared_kg = this->tared_kg_;
  s.box_state = this->box_shown_ ? box_state_str(this->shown_box_) : nullptr;
  s.base_unstable = this->wobble_level_.value >= WobbleMeter::FULL;
  s.cat_inside = this->occupied_ || this->cat_on_.on();
  s.still = this->vibrating_.known() && !this->vibrating_.on();
  const bool rests = !this->active_.on() && this->box_shown_ && this->shown_box_ == BoxState::NORMAL;
  s.litter_now_kg = rests && s.box_g > 0 ? s.scale_kg - (s.box_g + s.waste_g) / 1000.0f : NAN;
  s.zero_drift_g = this->zero_drift_->state;
  s.wobble_g = this->scale_wobble_->state;
  s.measured_box_g = this->measured_box_weight_->state;
  s.visits_today = this->daily_visits_.value;
  s.pees_today = this->daily_pees_.value;
  s.poops_today = this->daily_poops_.value;
  s.last_visit = this->visit_summary_;
  s.last_maintenance = this->maintenance_summary_;
  if (s.last_visit.at == UNDATED) s.last_visit.at = 0;
  if (s.last_maintenance.at == UNDATED) s.last_maintenance.at = 0;
  return s;
}

/** What moves with time or with a setting. */
void Litterbox::publish_minutely_() {
  const float full = this->full_litter_weight_->state;
  this->litter_level_->publish_state(full > 0.0f && !std::isnan(this->litter_kg_)
                                         ? clamp(this->litter_kg_ / full * 100.0f, 0.0f, 100.0f)
                                         : NAN);

  // Unknown until the first reset: "0 days" would claim a deadline nobody set.
  // Fractional so the last day still counts down, negative once overdue.
  const time_t changed = this->litter_changed_.value;
  const double due = changed + (double) this->litter_change_interval_->state * 86400;
  const auto now = this->clock_->now();
  this->deep_clean_timer_->publish_state(changed != 0 && now.is_valid() ? (due - now.timestamp) / 86400 : NAN);
  // The due moment itself needs no clock, so API clients get it at once.
  this->deep_clean_due_->publish_state(changed != 0 ? due : NAN);
  this->calibration_last_performed_->publish_state(this->calibrated_at_.value != 0 ? this->calibrated_at_.value : NAN);
}

}  // namespace esphome::litterbox
