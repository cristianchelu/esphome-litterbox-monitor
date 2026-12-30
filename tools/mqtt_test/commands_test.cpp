// What the box takes: docs/MQTT.md, "What the box takes".
#include "../../components/litterbox_mqtt/commands.h"

#include "check.h"  // after ArduinoJson, whose templates use the name T

using namespace esphome::litterbox;

static constexpr time_t NOW = 1798560000;

static Command read(const std::string &topic, const std::string &payload) {
  return read_command(topic, payload.data(), payload.size());
}
static bool refused(const std::string &topic, const std::string &payload) {
  const Command c = read(topic, payload);
  // Always with a reason to show.
  return c.ask == Ask::REFUSED && *c.error;
}
static bool takes(const std::string &topic, const std::string &payload, Ask ask, double value) {
  const Command c = read(topic, payload);
  return c.ask == ask && std::fabs(c.value - value) < 1e-4 && !*c.error;
}

// ---- Reading ----

static void test_settings() {
  SAME(takes("settings/litter_full_kg/set", "4.6", Ask::LITTER_FULL_KG, 4.6), true);
  SAME(takes("settings/deep_clean_days/set", "21", Ask::DEEP_CLEAN_DAYS, 21), true);
  SAME(takes("settings/box_g/set", " 1690\n", Ask::BOX_G, 1690), true);
  SAME(takes("settings/classification_g/set", "4.5", Ask::CLASSIFICATION_G, 4.5), true);
}
static void test_the_limits_of_a_setting() {
  const struct { const char *topic; Ask ask; double low, high, step; } all[] = {
      {"settings/litter_full_kg/set", Ask::LITTER_FULL_KG, 0, 20, 0.1},
      {"settings/deep_clean_days/set", Ask::DEEP_CLEAN_DAYS, 7, 30, 1},
      {"settings/box_g/set", Ask::BOX_G, 0, 10000, 1},
      {"settings/classification_g/set", Ask::CLASSIFICATION_G, 1, 20, 0.1},
  };
  for (const auto &s : all) {
    SAME(takes(s.topic, std::to_string(s.low), s.ask, s.low), true);
    SAME(takes(s.topic, std::to_string(s.high), s.ask, s.high), true);
    SAME(refused(s.topic, std::to_string(s.low - s.step)), true);
    SAME(refused(s.topic, std::to_string(s.high + s.step)), true);
  }
  SAME(refused("settings/deep_clean_days/set", "7.5"), true);
}
static void test_a_setting_is_a_bare_number() {
  for (const char *bad : {"\"5\"", "true", "null", "{\"value\":5}", "[5]", "5 6", "5x", "5,", "NaN", "Infinity", "1e999", "-", " ", "0x10"})
    SAME(refused("settings/box_g/set", bad), true);
}
static void test_an_unknown_topic_is_refused() {
  // With what the topic next to it would take.
  for (const char *topic : {"settings/colour/set", "settings/box_g/run", "settings/box_g", "settings//set", "", "set", "/", "stats"})
    SAME(refused(topic, "5"), true);
  for (const char *topic : {"actions/dance/run", "actions/scoop/set", "actions/scoop", "actions/a/scoop/run"})
    SAME(refused(topic, R"({"at":1798560000})"), true);
  for (const char *topic : {"cats//set", "cats/set", "cats/Luna/run", "cats/a/b/set"})
    SAME(refused(topic, R"({"kg":4})"), true);
}
static void test_an_emptied_topic_asks_nothing() {
  for (const char *topic : {"settings/box_g/set", "cats/Luna/set", "actions/scoop/run", "actions/dance/run"})
    SAME(read(topic, "").ask == Ask::NOTHING, true);
}
static void test_cats() {
  Command c = read("cats/Luna/set", R"({"kg":4.72,"id":"1f2e3d4c"})");
  SAME(c.ask == Ask::CAT_KG, true);
  SAME(c.cat, "Luna");
  SAME(c.value, 4.72f);
  c = read("cats/Țuțu/set", R"({"name":"Luni\u021ba"})");
  SAME(c.ask == Ask::RENAME_CAT, true);
  SAME(c.cat, "Țuțu");
  SAME(c.new_name, "Lunița");
  c = read("cats/Big Tom/set", R"({"remove":true})");
  SAME(c.ask == Ask::REMOVE_CAT, true);
  SAME(c.cat, "Big Tom");
}
static void test_what_a_cat_cannot_be_asked() {
  for (const char *bad : {"5", "{}", "[]", R"({"kg":"5"})", R"({"kg":null})", R"({"kg":20.1})", R"({"kg":-1})",
                          R"({"name":5})", R"({"name":""})", R"({"remove":false})", R"({"remove":"yes"})",
                          R"({"remove":1})", R"({"kg":4,"name":"Tom"})", R"({"kg":4,"remove":true})", R"({"kg":4)",
                          R"({"kg":4}x)", R"({"kg":4}{"kg":5})"})
    SAME(refused("cats/Luna/set", bad), true);
}
static void test_the_limits_of_a_cat() {
  SAME(takes("cats/Luna/set", R"({"kg":0})", Ask::CAT_KG, 0), true);
  SAME(takes("cats/Luna/set", R"({"kg":20})", Ask::CAT_KG, 20), true);
}
static void test_add_cat() {
  Command c = read("actions/add_cat/run", R"({"name":"Kitten","kg":1.4})");
  SAME(c.ask == Ask::ADD_CAT, true);
  SAME(c.cat, "Kitten");
  SAME(c.value, 1.4f);
  SAME(takes("actions/add_cat/run", R"({"name":"Kitten"})", Ask::ADD_CAT, 0), true);
  SAME(takes("actions/add_cat/run", R"({"name":"Kitten","kg":null})", Ask::ADD_CAT, 0), true);
  for (const char *bad : {"{}", R"({"kg":1.4})", R"({"name":""})", R"({"name":7})", R"({"name":"Kitten","kg":21})",
                          R"({"name":"Kitten","kg":"1.4"})", R"("Kitten")", R"({"name":"Kit\u0000ten"})"})
    SAME(refused("actions/add_cat/run", bad), true);
}
static void test_actions_with_a_time() {
  const struct { const char *topic; Ask ask; } all[] = {{"actions/scoop/run", Ask::SCOOP},
                                                        {"actions/deep_clean/run", Ask::DEEP_CLEAN},
                                                        {"actions/calibrate_tare/run", Ask::CALIBRATE_TARE}};
  for (const auto &a : all) {
    // What the box doesn't know it skips.
    const Command c = read(a.topic, R"({"at":1798560000,"visits":3,"waste_g":146})");
    SAME(c.ask == a.ask, true);
    SAME((double) c.at, NOW);
    for (const char *bad : {"{}", "5", R"({"at":null})", R"({"at":"1798560000"})", R"({"at":0})", R"({"at":-5})",
                            R"({"at":86400})", R"({"at":1798560000000})", R"({"at":true})"})
      SAME(refused(a.topic, bad), true);
  }
}
static void test_a_time_with_a_fraction() {
  const Command c = read("actions/scoop/run", R"({"at":1798560000.75})");
  SAME(c.ask == Ask::SCOOP, true);
  SAME((double) c.at, NOW);
}
static void test_calibrate_weight() {
  const Command c = read("actions/calibrate_weight/run", R"({"at":1798560000,"kg":5.0})");
  SAME(c.ask == Ask::CALIBRATE_WEIGHT, true);
  SAME(c.value, 5);
  SAME((double) c.at, NOW);
  for (const char *bad : {R"({"at":1798560000})", R"({"kg":5})", R"({"at":1798560000,"kg":0})",
                          R"({"at":1798560000,"kg":40.1})", R"({"at":1798560000,"kg":"5"})"})
    SAME(refused("actions/calibrate_weight/run", bad), true);
}
static void test_names_without_the_spaces_around_them() {
  // The box takes them off too: a name compared with them would be another cat.
  SAME(read("actions/add_cat/run", R"({"name":" Big Tom "})").cat, "Big Tom");
  SAME(read("cats/Luna/set", R"({"name":" Tom"})").new_name, "Tom");
  SAME(refused("actions/add_cat/run", R"({"name":"  "})"), true);
}
static void test_text_that_result_could_not_repeat() {
  for (const char *bad : {R"({"kg":4,"id":"\u0001"})", "{\"kg\":4,\"id\":\"\x01\"}", "{\"kg\":4,\"id\":\"\xff\xc3\"}",
                          "{\"kg\":4,\"id\":\"\xc3\"}", "{\"kg\":4,\"id\":\"\xe2\x82\"}"}) {
    SAME(refused("cats/Luna/set", bad), true);
    SAME(read("cats/Luna/set", bad).payload, "null");
  }
  SAME(takes("cats/Luna/set", "{\"kg\":4,\"id\":\"a\\nb \xc8\x9b \xe2\x82\xac \xf0\x9f\x90\x88\"}", Ask::CAT_KG, 4), true);
}
static void test_too_long_to_read() {
  SAME(refused("cats/Luna/set", R"({"kg":4,"id":")" + std::string(COMMAND_LEN, 'a') + "\"}"), true);
}

// ---- Deciding ----

/** A box at rest with its clock set, that knows both names. */
static BoxNow rest() {
  BoxNow box;
  box.clock = NOW;
  box.knows_cat = box.knows_new_name = true;
  return box;
}
static bool is(const Command &c, const BoxNow &box, Verdict verdict) {
  const Answer a = judge(c, box);
  return a.verdict == verdict && (a.verdict == Verdict::REFUSE) == (*a.error != 0);
}
static Command at(const char *action, time_t when) {
  return read(std::string("actions/") + action + "/run", "{\"at\":" + std::to_string(when) + ",\"kg\":5}");
}

static void test_what_can_be_done_at_once() {
  for (const Command &c : {read("settings/box_g/set", "1690"), read("cats/Luna/set", R"({"kg":4})"),
                           read("cats/Luna/set", R"({"name":"Tom"})"), read("cats/Luna/set", R"({"remove":true})"),
                           at("scoop", NOW - 3600), at("deep_clean", NOW - 3600), at("calibrate_tare", NOW)})
    SAME(is(c, rest(), Verdict::DO), true);
}
static void test_unreadable_stays_refused() {
  const Command c = read("settings/box_g/set", "x");
  SAME(is(c, rest(), Verdict::REFUSE), true);
  SAME(judge(c, rest()).error, c.error);
}
static void test_a_visit_holds_up_cats_and_scoops_only() {
  BoxNow box = rest();
  box.in_use = true;
  for (const Command &c : {read("cats/Luna/set", R"({"kg":4})"), read("cats/Luna/set", R"({"name":"Tom"})"),
                           read("cats/Luna/set", R"({"remove":true})"), at("scoop", NOW - 60)})
    SAME(is(c, box, Verdict::WAIT), true);
  box.knows_cat = false;
  SAME(is(read("actions/add_cat/run", R"({"name":"Kitten"})"), box, Verdict::WAIT), true);
  SAME(is(read("settings/box_g/set", "1690"), box, Verdict::DO), true);
  SAME(is(at("deep_clean", NOW - 60), box, Verdict::DO), true);
}
static void test_a_scoop_goes_by_the_last_visit() {
  BoxNow box = rest();
  box.cat_in_since = true;
  SAME(is(at("scoop", NOW - 60), box, Verdict::REFUSE), true);
  // It can't tell yet: the visit isn't over, or the box has just started.
  box.in_use = true;
  SAME(is(at("scoop", NOW - 60), box, Verdict::WAIT), true);
}
static void test_a_late_clean_waits_for_the_clock() {
  BoxNow box = rest();
  box.clock = 0;
  box.cat_in_since = true;
  SAME(is(at("scoop", NOW - 60), box, Verdict::WAIT), true);
  SAME(is(at("deep_clean", NOW - 60), box, Verdict::WAIT), true);
}
static void test_a_clean_in_the_future() {
  for (const char *action : {"scoop", "deep_clean"}) {
    // Clocks differ a little.
    SAME(is(at(action, NOW + 30), rest(), Verdict::DO), true);
    SAME(is(at(action, NOW + 31), rest(), Verdict::REFUSE), true);
  }
}
static void test_an_older_deep_clean() {
  BoxNow box = rest();
  box.last_deep_clean = NOW - 100;
  SAME(is(at("deep_clean", NOW - 200), box, Verdict::DONE), true);
  SAME(is(at("deep_clean", NOW - 100), box, Verdict::DONE), true);
  SAME(is(at("deep_clean", NOW - 50), box, Verdict::DO), true);
}
static void test_calibrating_is_now_or_not_at_all() {
  BoxNow box = rest();
  box.tared = true;
  for (const char *step : {"calibrate_tare", "calibrate_weight"}) {
    SAME(is(at(step, NOW - 30), box, Verdict::DO), true);
    SAME(is(at(step, NOW + 30), box, Verdict::DO), true);
    SAME(is(at(step, NOW - 31), box, Verdict::REFUSE), true);
    SAME(is(at(step, NOW + 31), box, Verdict::REFUSE), true);
    BoxNow no_clock = box;
    no_clock.clock = 0;
    SAME(is(at(step, NOW), no_clock, Verdict::REFUSE), true);
  }
  SAME(is(at("calibrate_weight", NOW), rest(), Verdict::REFUSE), true);  // not tared
}
static void test_one_calibration_step_at_a_time() {
  BoxNow box = rest();
  box.tared = box.calibrating = true;
  for (const char *step : {"calibrate_tare", "calibrate_weight"}) SAME(is(at(step, NOW), box, Verdict::REFUSE), true);
}
static void test_what_is_already_so_is_done() {
  BoxNow box = rest();
  SAME(is(read("actions/add_cat/run", R"({"name":"Luna"})"), box, Verdict::DONE), true);
  box.knows_cat = false;
  SAME(is(read("cats/Luna/set", R"({"remove":true})"), box, Verdict::DONE), true);
  SAME(is(read("cats/Luna/set", R"({"name":"Tom"})"), box, Verdict::DONE), true);
}
static void test_a_cat_the_box_does_not_know() {
  BoxNow box = rest();
  box.knows_cat = box.knows_new_name = false;
  SAME(is(read("cats/Luna/set", R"({"kg":4})"), box, Verdict::REFUSE), true);
  SAME(is(read("cats/Luna/set", R"({"name":"Tom"})"), box, Verdict::REFUSE), true);
  SAME(is(read("actions/add_cat/run", R"({"name":"Luna"})"), box, Verdict::DO), true);
}

// ---- Answering ----

static void test_result_repeats_the_command() {
  const char *topic = "actions/add_cat/run";
  const Command c = read(topic, R"({"name": "Kitten", "kg": 1.4, "id": "1f2e3d4c"})");
  SAME(result_json(topic, c, "The box knows 5 cats already", NOW),
       R"({"topic":"actions/add_cat/run","payload":{"name":"Kitten","kg":1.4,"id":"1f2e3d4c"},"ok":false,"error":"The box knows 5 cats already","at":1798560000})");
  SAME(result_json(topic, c, "", NOW),
       R"({"topic":"actions/add_cat/run","payload":{"name":"Kitten","kg":1.4,"id":"1f2e3d4c"},"ok":true,"error":null,"at":1798560000})");
}
static void test_result_of_what_was_refused() {
  Command c = read("settings/box_g/set", "99999");
  SAME(result_json("settings/box_g/set", c, "Too much", 0),
       R"({"topic":"settings/box_g/set","payload":99999,"ok":false,"error":"Too much","at":null})");
  c = read("settings/box_g/set", "{oops");
  SAME(result_json("settings/box_g/set", c, "Unreadable", 0),
       R"({"topic":"settings/box_g/set","payload":null,"ok":false,"error":"Unreadable","at":null})");
}

int main() {
  const Test tests[] = {
      T(settings), T(the_limits_of_a_setting), T(a_setting_is_a_bare_number), T(an_unknown_topic_is_refused),
      T(an_emptied_topic_asks_nothing), T(cats), T(what_a_cat_cannot_be_asked), T(the_limits_of_a_cat), T(add_cat),
      T(actions_with_a_time), T(a_time_with_a_fraction), T(calibrate_weight), T(too_long_to_read),
      T(names_without_the_spaces_around_them), T(text_that_result_could_not_repeat), T(one_calibration_step_at_a_time),
      T(what_can_be_done_at_once), T(unreadable_stays_refused), T(a_visit_holds_up_cats_and_scoops_only),
      T(a_scoop_goes_by_the_last_visit), T(a_late_clean_waits_for_the_clock), T(a_clean_in_the_future),
      T(an_older_deep_clean), T(calibrating_is_now_or_not_at_all), T(what_is_already_so_is_done),
      T(a_cat_the_box_does_not_know), T(result_repeats_the_command), T(result_of_what_was_refused)};
  return run_tests(tests);
}
