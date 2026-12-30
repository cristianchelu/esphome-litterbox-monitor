#pragma once
// What the box says over MQTT: docs/MQTT.md, "What the box says". Free of
// ESPHome, so it runs on a computer (tools/mqtt_test).
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <optional>

namespace esphome::litterbox {

/**
 * Writes JSON into a buffer. All of it or none: len() is 0 if it didn't fit.
 * A value that isn't there, as opposed to unknown, leaves its field out.
 */
class JsonWriter {
 public:
  JsonWriter(char *buf, size_t size) : buf_(buf), size_(size) {}

  /** The whole message without a key, an object in it with one. */
  void open(const char *key = nullptr) {
    this->key_(key);
    this->put_("{");
    this->first_ = true;
  }
  void close() {
    this->put_("}");
    this->first_ = false;
  }
  /** NAN is null. */
  void number(const char *key, double value, int decimals = 0) {
    if (!std::isfinite(value)) return this->null(key);
    this->key_(key);
    this->put_("%.*f", decimals, value);
  }
  void number(const char *key, const std::optional<float> &value, int decimals = 0) {
    if (value) this->number(key, (double) *value, decimals);
  }
  /** Unix seconds; 0 is null. */
  void time(const char *key, time_t at) { this->number(key, at ? (double) at : NAN); }
  void flag(const char *key, bool value) {
    this->key_(key);
    this->put_(value ? "true" : "false");
  }
  void text(const char *key, const char *value) {
    if (value == nullptr) return this->null(key);
    this->key_(key);
    this->quoted_(value);
  }
  void null(const char *key) {
    this->key_(key);
    this->put_("null");
  }

  size_t len() const { return this->fits_ ? this->len_ : 0; }
  /** Of what is written so far (FNV-1a). */
  uint32_t hash() const {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < this->len(); i++) hash = (hash ^ (uint8_t) this->buf_[i]) * 16777619u;
    return hash;
  }

 private:
  void key_(const char *key) {
    if (!this->first_) this->put_(",");
    this->first_ = false;
    if (key == nullptr) return;
    this->quoted_(key);
    this->put_(":");
  }
  void quoted_(const char *text) {
    this->put_("\"");
    for (; *text; text++) {
      if (*text == '"' || *text == '\\') this->put_("\\");
      this->put_("%c", (uint8_t) *text < 0x20 ? ' ' : *text);
    }
    this->put_("\"");
  }
  __attribute__((format(printf, 2, 3))) void put_(const char *format, ...) {
    if (!this->fits_) return;
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(this->buf_ + this->len_, this->size_ - this->len_, format, args);
    va_end(args);
    this->fits_ = n >= 0 && (size_t) n < this->size_ - this->len_;
    if (this->fits_) this->len_ += n;
  }

  char *buf_;
  size_t size_, len_{0};
  bool fits_{true}, first_{true};
};

struct CatStats {
  const char *name{nullptr};  // null or empty: no cat
  float kg{0};                // 0 = not weighed yet
  int visits_today{0}, pees_today{0}, poops_today{0};
};
struct VisitStats {
  time_t at{0};
  const char *cat{nullptr};   // null: it matched none
  const char *type{nullptr};  // null: no visit since the box started
  int duration_s{0};
};
struct MaintenanceStats {
  time_t at{0};
  const char *type{nullptr};  // null: none since the box started
  std::optional<float> added_g{};
};

/** NAN and a time of 0 are unknown. What is optional is left out by a box without it. */
struct Stats {
  const char *name{nullptr}, *project{nullptr}, *fw{nullptr}, *power{nullptr};
  time_t at{0};
  uint32_t heartbeat_s{0};
  int pending{0};
  float waste_g{NAN}, visits_since_clean{NAN}, litter_kg{NAN};
  float litter_full_kg{NAN};  // 0 = not set
  float deep_clean_days{NAN};
  time_t deep_clean_due{0};
  float box_g{NAN};  // 0 = not set
  float classification_g{NAN}, scale_kg{NAN};
  const char *box_state{nullptr};
  bool base_unstable{false};
  float zero_drift_g{NAN};
  time_t calibrated_at{0};
  float rssi{NAN}, match_tolerance{NAN};
  CatStats cats[5];
  VisitStats last_visit;
  MaintenanceStats last_maintenance;

  std::optional<bool> scale_problem;
  std::optional<float> measured_box_g, wobble_g, chip_temp_c;
  std::optional<uint32_t> uptime_s;
  const char *reset_reason{nullptr};  // null: left out
};

/** What is news when it changes. */
inline void steady_stats(JsonWriter &json, const Stats &s) {
  json.text("kind", "litterbox");
  json.text("name", s.name);
  json.text("project", s.project);
  json.text("fw", s.fw);
  json.text("power", s.power);
  json.number("heartbeat_s", s.heartbeat_s);
  json.number("pending", s.pending);
  json.number("waste_g", s.waste_g);
  json.number("visits_since_clean", s.visits_since_clean);
  json.number("litter_kg", s.litter_kg, 2);
  json.number("litter_full_kg", s.litter_full_kg > 0 ? s.litter_full_kg : NAN, 3);
  json.number("deep_clean_days", s.deep_clean_days);
  json.time("deep_clean_due", s.deep_clean_due);
  json.number("box_g", s.box_g > 0 ? s.box_g : NAN);
  json.number("classification_g", s.classification_g, 1);
  json.text("box_state", s.box_state);
  json.flag("base_unstable", s.base_unstable);
  json.time("calibrated_at", s.calibrated_at);
  json.number("match_tolerance", s.match_tolerance, 2);
  if (s.scale_problem) json.flag("scale_problem", *s.scale_problem);
  json.number("measured_box_g", s.measured_box_g);
  json.number("wobble_g", s.wobble_g);
  if (s.reset_reason) json.text("reset_reason", s.reset_reason);

  json.open("cats");
  for (const CatStats &cat : s.cats) {
    if (cat.name == nullptr || !*cat.name) continue;
    json.open(cat.name);
    json.number("kg", cat.kg > 0 ? cat.kg : NAN, 2);
    json.number("visits_today", cat.visits_today);
    json.number("pees_today", cat.pees_today);
    json.number("poops_today", cat.poops_today);
    json.close();
  }
  json.close();

  if (s.last_visit.type) {
    json.open("last_visit");
    json.time("at", s.last_visit.at);
    json.text("cat", s.last_visit.cat);
    json.text("type", s.last_visit.type);
    json.number("duration_s", s.last_visit.duration_s);
    json.close();
  } else {
    json.null("last_visit");
  }
  if (s.last_maintenance.type) {
    json.open("last_maintenance");
    json.time("at", s.last_maintenance.at);
    json.text("type", s.last_maintenance.type);
    json.number("added_g", s.last_maintenance.added_g);
    json.close();
  } else {
    json.null("last_maintenance");
  }
}

/** What always moves, so that a change is no reason to send. */
inline void moving_stats(JsonWriter &json, const Stats &s) {
  json.time("at", s.at);
  json.number("scale_kg", s.scale_kg, 3);
  json.number("zero_drift_g", s.zero_drift_g);
  json.number("rssi", s.rssi);
  json.number("chip_temp_c", s.chip_temp_c, 1);
  if (s.uptime_s) json.number("uptime_s", *s.uptime_s);
}

struct Message {
  size_t len;            // 0: it didn't fit
  uint32_t fingerprint;  // another one is news
};

/** Room for five cats with the longest names, and 512 bytes a box adds of its own. */
static constexpr size_t STATS_LEN = 2560;
static constexpr size_t LIVE_LEN = 192;

/** For `stats`. A box with fields of its own writes the same with those in between. */
inline Message stats_json(char *buf, size_t size, const Stats &s) {
  JsonWriter json(buf, size);
  json.open();
  steady_stats(json, s);
  const uint32_t fingerprint = json.hash();
  moving_stats(json, s);
  json.close();
  return {json.len(), fingerprint};
}

struct Live {
  float kg{NAN};
  float litter_kg{NAN};  // NAN unless the box is at rest
  bool cat_inside{false};
  const char *box_state{nullptr};
  bool still{false};
  const char *calibration{nullptr};  // null: none going on
  std::optional<float> tared_g;
};

/** For `live`. Its length, 0 if it didn't fit. */
inline size_t live_json(char *buf, size_t size, const Live &l) {
  JsonWriter json(buf, size);
  json.open();
  json.number("kg", l.kg, 3);
  json.number("litter_kg", l.cat_inside ? NAN : l.litter_kg, 3);
  json.flag("cat_inside", l.cat_inside);
  json.text("box_state", l.box_state);
  json.flag("still", l.still);
  json.text("calibration", l.calibration);
  json.number("tared_g", l.tared_g);
  json.close();
  return json.len();
}

}  // namespace esphome::litterbox
