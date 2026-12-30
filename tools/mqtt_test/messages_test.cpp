// What the box says: docs/MQTT.md, "What the box says".
#include <ArduinoJson.h>

#include "check.h"  // after ArduinoJson, whose templates use the name T

#include "../../components/litterbox_mqtt/messages.h"

using namespace esphome::litterbox;

/** The example in docs/MQTT.md. */
static Stats example() {
  Stats s;
  s.name = "Litterbox";
  s.project = "litterbox";
  s.fw = "9c41e07b";
  s.power = "mains";
  s.at = 1798560000;
  s.heartbeat_s = 300;
  s.pending = 0;
  s.waste_g = 146;
  s.visits_since_clean = 3;
  s.litter_kg = 4.12f;
  s.litter_full_kg = 4.6f;
  s.deep_clean_days = 21;
  s.deep_clean_due = 1799500000;
  s.box_g = 1690;
  s.classification_g = 4;
  s.scale_kg = 5.956f;
  s.box_state = "normal";
  s.zero_drift_g = 12;
  s.calibrated_at = 1790000000;
  s.rssi = -67;
  s.match_tolerance = 0.1f;
  s.cats[0] = {"Luna", 4.61f, 3, 2, 1};
  s.cats[1] = {"Țuțu", 0, 0, 0, 0};
  s.last_visit = {1798558800, "Luna", "urination", 74};
  s.last_maintenance.at = 1798500000;
  s.last_maintenance.type = "scoop";
  return s;
}

struct Said {
  char text[STATS_LEN];
  Message message;
  JsonDocument json;
  bool readable;
  explicit Said(const Stats &s) : message(stats_json(text, sizeof(text), s)) {
    readable = message.len > 0 && !deserializeJson(json, text, message.len);
  }
};
/** Nothing missing, nothing more, whatever the order. ArduinoJson reads short numbers as float. */
static bool alike(JsonVariantConst a, JsonVariantConst b) {
  if (a.is<JsonObjectConst>() && b.is<JsonObjectConst>()) {
    if (a.size() != b.size()) return false;
    for (JsonPairConst field : a.as<JsonObjectConst>())
      if (!b[field.key()].is<JsonVariantConst>() || !alike(field.value(), b[field.key()])) return false;
    return true;
  }
  if (a.is<double>() && b.is<double>()) return std::fabs(a.as<double>() - b.as<double>()) < 1e-5;
  return a == b;
}
static uint32_t fingerprint(const Stats &s) { return Said(s).message.fingerprint; }

static void test_the_example_in_the_docs() {
  Said said(example());
  JsonDocument want;
  deserializeJson(want, R"({"kind":"litterbox","name":"Litterbox","project":"litterbox","fw":"9c41e07b",
    "power":"mains","at":1798560000,"heartbeat_s":300,"pending":0,"waste_g":146,"visits_since_clean":3,
    "litter_kg":4.12,"litter_full_kg":4.6,"deep_clean_days":21,"deep_clean_due":1799500000,"box_g":1690,
    "classification_g":4.0,"scale_kg":5.956,"box_state":"normal","base_unstable":false,"zero_drift_g":12,
    "calibrated_at":1790000000,"rssi":-67,"match_tolerance":0.1,
    "cats":{"Luna":{"kg":4.61,"visits_today":3,"pees_today":2,"poops_today":1},
            "Țuțu":{"kg":null,"visits_today":0,"pees_today":0,"poops_today":0}},
    "last_visit":{"at":1798558800,"cat":"Luna","type":"urination","duration_s":74},
    "last_maintenance":{"at":1798500000,"type":"scoop"}})");
  SAME(said.readable, true);
  SAME(alike(said.json, want), true);
}
static void test_unknown_is_null() {
  Said said{Stats{}};
  SAME(said.readable, true);
  for (const char *key : {"at", "waste_g", "visits_since_clean", "litter_kg", "litter_full_kg", "deep_clean_due", "box_g",
                          "scale_kg", "zero_drift_g", "calibrated_at", "rssi", "last_visit", "last_maintenance"}) {
    SAME(said.json[key].is<JsonVariant>(), true);
    SAME(said.json[key].isNull(), true);
  }
  SAME(said.json["cats"].is<JsonObject>(), true);
  SAME((double) said.json["cats"].size(), 0);
}
static void test_a_setting_of_0_is_not_set() {
  Stats s = example();
  s.box_g = s.litter_full_kg = 0;
  Said said(s);
  SAME(said.json["box_g"].isNull(), true);
  SAME(said.json["litter_full_kg"].isNull(), true);
}
static void test_an_unknown_cat() {
  Stats s = example();
  s.last_visit.cat = nullptr;
  Said said(s);
  SAME(said.json["last_visit"]["cat"].isNull(), true);
  SAME(said.json["last_visit"]["type"].as<std::string>(), "urination");
}
static void test_what_a_box_lacks_is_left_out() {
  Said without(example());
  Stats s = example();
  s.scale_problem = true;
  s.measured_box_g = NAN;
  s.wobble_g = 3;
  s.chip_temp_c = 41.26f;
  s.uptime_s = 77;
  s.reset_reason = "deep sleep";
  s.last_maintenance.added_g = 1250;
  Said with(s);
  for (const char *key : {"scale_problem", "measured_box_g", "wobble_g", "chip_temp_c", "uptime_s", "reset_reason"}) {
    SAME(without.json[key].is<JsonVariant>(), false);
    SAME(with.json[key].is<JsonVariant>(), true);
  }
  SAME(without.json["last_maintenance"]["added_g"].is<JsonVariant>(), false);
  SAME(with.json["last_maintenance"]["added_g"].as<double>(), 1250);
  SAME(with.json["measured_box_g"].isNull(), true);
  SAME(with.json["chip_temp_c"].as<float>(), 41.3f);
}
static void test_text_is_escaped() {
  Stats s = example();
  s.name = "The \"big\" box\\\n";
  Said said(s);
  SAME(said.readable, true);
  SAME(said.json["name"].as<std::string>(), "The \"big\" box\\ ");
}

static void test_the_longest_fits() {
  Stats s;
  const char *longest = "1234567890123456789012345678901";  // 31, as long as ESPHome lets a name be
  const char *cats[] = {"AAAAAAAAAAAAAAAAAAAAAAA", "BBBBBBBBBBBBBBBBBBBBBBB", "CCCCCCCCCCCCCCCCCCCCCCC",
                        "DDDDDDDDDDDDDDDDDDDDDDD", "EEEEEEEEEEEEEEEEEEEEEEE"};
  s.name = "\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"";
  s.project = longest;
  s.fw = "9c41e07b";
  s.power = "battery";
  s.at = s.deep_clean_due = s.calibrated_at = 4102444800;
  s.heartbeat_s = s.pending = 2147483647;
  s.waste_g = s.visits_since_clean = s.litter_kg = s.litter_full_kg = s.box_g = s.scale_kg = s.zero_drift_g = -9999999;
  s.litter_full_kg = s.box_g = 9999999;
  s.deep_clean_days = 30;
  s.classification_g = 20;
  s.box_state = "normal";
  s.rssi = -127;
  s.match_tolerance = 0.1f;
  for (int i = 0; i < 5; i++) s.cats[i] = {cats[i], 20, 2147483647, 2147483647, 2147483647};
  s.last_visit = {4102444800, cats[0], "no_elimination", 2147483647};
  s.last_maintenance = {4102444800, "deep_clean", -9999999};
  s.scale_problem = false;
  s.measured_box_g = s.wobble_g = s.chip_temp_c = -9999999;
  s.uptime_s = 4294967295;
  s.reset_reason = longest;
  Said said(s);
  SAME(said.readable, true);
  SAME((double) said.json["cats"].size(), 5);
  // Room for what a box adds of its own.
  SAME(said.message.len + 512 < STATS_LEN, true);
}
static void test_never_half_a_message() {
  const Stats s = example();
  char text[STATS_LEN];
  const size_t len = stats_json(text, sizeof(text), s).len;
  SAME(len > 0, true);
  SAME((double) stats_json(text, len + 1, s).len, len);
  for (size_t room : {len, len - 1, len / 2, (size_t) 2, (size_t) 1, (size_t) 0}) SAME((double) stats_json(text, room, s).len, 0);
}
static void test_what_always_moves_is_no_news() {
  const uint32_t before = fingerprint(example());
  Stats s = example();
  s.at += 60;
  s.uptime_s = 60;
  s.rssi = -70;
  s.scale_kg += 0.1f;
  s.zero_drift_g += 1;
  s.chip_temp_c = 40;
  s.litter_kg += 0.001f;
  SAME(fingerprint(s), before);
}
static void test_anything_else_is_news() {
  const uint32_t before = fingerprint(example());
  SAME(before != 0, true);
  void (*const changes[])(Stats &) = {
      [](Stats &s) { s.pending = 1; },
      [](Stats &s) { s.waste_g = 0; },
      [](Stats &s) { s.litter_kg = 4.2f; },
      [](Stats &s) { s.box_g = 1700; },
      [](Stats &s) { s.classification_g = 5; },
      [](Stats &s) { s.calibrated_at++; },
      [](Stats &s) { s.box_state = "off"; },
      [](Stats &s) { s.base_unstable = true; },
      [](Stats &s) { s.scale_problem = true; },
      [](Stats &s) { s.cats[1].kg = 3; },
      [](Stats &s) { s.cats[1].name = "Tutu"; },
      [](Stats &s) { s.cats[4] = {"Fifth", 0, 0, 0, 0}; },
      [](Stats &s) { s.cats[0].poops_today++; },
      [](Stats &s) { s.last_visit.at++; },
      [](Stats &s) { s.last_maintenance.type = "top_up"; },
  };
  for (auto change : changes) {
    Stats s = example();
    change(s);
    SAME(fingerprint(s) != before, true);
  }
}
static void test_fields_of_its_own() {
  char text[STATS_LEN];
  JsonWriter json(text, sizeof(text));
  json.open();
  steady_stats(json, example());
  json.flag("auto_box_weight", true);
  const uint32_t fingerprint = json.hash();
  moving_stats(json, example());
  json.number("battery_v", 4.037, 2);
  json.close();
  JsonDocument read;
  SAME(json.len() > 0 && !deserializeJson(read, text, json.len()), true);
  SAME(read["auto_box_weight"].as<bool>(), true);
  SAME(read["battery_v"].as<float>(), 4.04f);
  SAME(fingerprint != ::fingerprint(example()), true);
}

static std::string live(const Live &l) {
  char text[LIVE_LEN];
  return std::string(text, live_json(text, sizeof(text), l));
}
static void test_live() {
  Live l;
  l.kg = 5.956f;
  l.litter_kg = 4.12f;
  l.box_state = "normal";
  l.still = true;
  SAME(live(l), R"({"kg":5.956,"litter_kg":4.120,"cat_inside":false,"box_state":"normal","still":true,"calibration":null})");
  l.tared_g = -12.4f;
  l.calibration = "taring";
  SAME(live(l), R"({"kg":5.956,"litter_kg":4.120,"cat_inside":false,"box_state":"normal","still":true,"calibration":"taring","tared_g":-12})");
}
static void test_no_litter_weight_with_a_cat_in_it() {
  Live l;
  l.litter_kg = 9;
  l.cat_inside = true;
  JsonDocument read;
  deserializeJson(read, live(l));
  SAME(read["cat_inside"].as<bool>(), true);
  SAME(read["litter_kg"].isNull(), true);
}
static void test_the_longest_live_fits() {
  Live l;
  l.kg = l.litter_kg = l.tared_g.emplace(-999999.0f);
  l.box_state = "normal";
  l.calibration = "weighing";
  SAME(live(l).empty(), false);
}

int main() {
  const Test tests[] = {T(the_example_in_the_docs), T(unknown_is_null), T(a_setting_of_0_is_not_set), T(an_unknown_cat),
                        T(what_a_box_lacks_is_left_out), T(text_is_escaped), T(the_longest_fits),
                        T(never_half_a_message), T(what_always_moves_is_no_news), T(anything_else_is_news),
                        T(fields_of_its_own), T(live), T(no_litter_weight_with_a_cat_in_it), T(the_longest_live_fits)};
  return run_tests(tests);
}
