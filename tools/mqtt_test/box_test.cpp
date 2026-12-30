// The box and its MQTT side together, with a broker.
#include <ArduinoJson.h>

#include "../../components/litterbox_mqtt/litterbox_mqtt.h"
#include "test_box.h"

#define SAME(a, b) \
  do { \
    const std::string a_ = (a), b_ = (b); \
    if (a_ != b_) { \
      printf("  line %d: %s is\n      %s\n  not %s\n", __LINE__, #a, a_.c_str(), b_.c_str()); \
      failures++; \
    } \
  } while (0)
#define IS(a, want) NEAR(a, want, 0)

static const std::string ROOT = "cathealth/litterbox/";
static time_t now() { return 1798000000 + fake_ms / 1000; }

struct Side {
  mqtt::MQTTClientComponent client;
  std::unique_ptr<LitterboxMqtt> made;
};
struct Wired : Side, Box {
  LitterboxMqtt &mqtt{*made};
  explicit Wired(esp_reset_reason_t why = ESP_RST_POWERON)
      : Box(why, nullptr, [this](Litterbox &with) {
          made = std::make_unique<LitterboxMqtt>(&with, &client, "cathealth/litterbox");
        }) {
    mqtt.setup();
  }

  void run(float level, float s) {
    for (int i = 0; i < s * 10; i++) {
      for (int k = 0; k < 10; k++) step();
      scale.publish_state(level / 1000.0f);
    }
  }
  void step() {
    tick();
    client.loop();
    mqtt.loop();
  }
  /** At rest and scooped, connected, with what that sends out of the way. */
  void ready() {
    run(LEVEL_G, 20);
    box.reset_clean();
    box.set_cat_weight(0, CAT_G / 1000);
    client.connect();
    run(LEVEL_G, 20);
    fake_broker.sent.clear();
  }
  void visit_of_luna(float g) {
    run(LEVEL_G + 2500, 0.3);
    for (int i = 0; i < 20; i++) run(LEVEL_G + CAT_G + (i % 2 ? 40 : 0), 1);
    run(LEVEL_G + CAT_G, 15);
    run(LEVEL_G + 2500, 0.3);
    run(LEVEL_G + g, 30);
  }
  /** From the app, kept by the broker. */
  void ask(const std::string &topic, const std::string &payload, bool retain = true) {
    client.arrives(ROOT + topic, payload, retain);
  }
};
static std::string kept(const std::string &topic) {
  const auto it = fake_broker.kept.find(ROOT + topic);
  return it == fake_broker.kept.end() ? "" : it->second;
}
static int times(const std::string &topic) {
  int n = 0;
  for (const Sent &s : fake_broker.sent) n += s.topic == ROOT + topic;
  return n;
}
/** Which of all that was sent; -1 = it wasn't. */
static int place(const std::string &topic, bool last = false) {
  int at = -1;
  for (size_t i = 0; i < fake_broker.sent.size(); i++)
    if (fake_broker.sent[i].topic == ROOT + topic && (at < 0 || last)) at = i;
  return at;
}
static JsonDocument json(const std::string &topic) {
  JsonDocument read;
  deserializeJson(read, kept(topic));
  return read;
}
static std::string outcome() {
  JsonDocument result = json("result");
  if (result.isNull()) return "none";
  return result["ok"].as<bool>() ? "ok" : result["error"].as<std::string>();
}
static std::string at(time_t when) { return "{\"at\":" + std::to_string(when) + "}"; }

// ---- What it says ----

static void test_says_everything_on_connecting() {
  Wired b;
  b.run(LEVEL_G, 20);
  IS(fake_broker.sent.size(), 0);
  b.client.connect();
  b.run(LEVEL_G, 1.5);
  JsonDocument stats = json("stats");
  SAME(stats["kind"].as<std::string>(), "litterbox");
  SAME(stats["name"].as<std::string>(), "Litterbox");
  SAME(stats["project"].as<std::string>(), "litterbox");
  SAME(stats["fw"].as<std::string>(), "9c41e07b");
  SAME(stats["power"].as<std::string>(), "mains");
  NEAR(stats["at"].as<double>(), now(), 2);
  IS(stats["heartbeat_s"].as<int>(), 300);
  NEAR(stats["scale_kg"].as<double>(), 5, 0.001);
  IS(stats["box_g"].as<double>(), BOX_G);
  IS(stats["cats"]["Luna"].is<JsonObject>(), true);
  IS(stats["cats"].size(), 1);
  IS(stats["uptime_s"].as<int>() >= 20, true);
}
static void test_live_every_second_and_not_kept() {
  Wired b;
  b.ready();
  b.run(LEVEL_G, 10);
  NEAR(times("live"), 10, 1);
  SAME(kept("live"), "");
  JsonDocument live;
  deserializeJson(live, fake_broker.sent[place("live", true)].payload);
  NEAR(live["litter_kg"].as<double>(), 3.5, 0.001);
  IS(live["still"].as<bool>(), true);
  SAME(live["box_state"].as<std::string>(), "normal");
}
static void test_stats_only_with_news_or_every_five_minutes() {
  Wired b;
  b.ready();
  b.run(LEVEL_G, 270);
  IS(times("stats"), 0);
  b.run(LEVEL_G, 40);
  IS(times("stats"), 1);
  fake_broker.sent.clear();
  b.interval.change(20);
  b.run(LEVEL_G, 5);
  IS(times("stats"), 1);
  IS(json("stats")["deep_clean_days"].as<int>(), 20);
}
static void test_a_visit() {
  Wired b;
  b.ready();
  b.visit_of_luna(60);
  JsonDocument stats = json("stats");
  NEAR(stats["waste_g"].as<double>(), 60, 2);
  IS(stats["cats"]["Luna"]["visits_today"].as<int>(), 1);
  SAME(stats["last_visit"]["cat"].as<std::string>(), "Luna");
}
static void test_a_visit_record_waits_for_the_broker() {
  fake_journal.assign(80 * VisitStore::SECTOR, 0xFF);
  Wired b;
  b.ready();
  b.client.disconnect();
  b.visit_of_luna(60);
  run_task_once();
  IS(b.box.unsent_visits(), 1);
  IS(times("visit/last"), 0);
  b.client.connect();
  run_task_once();
  IS(b.box.unsent_visits(), 0);
  IS(times("visit/last"), 1);
  SAME(kept("visit/last").substr(0, 4), "LBV1");
}
static void test_says_nothing_without_a_connection() {
  Wired b;
  b.ready();
  b.client.disconnect();
  b.run(LEVEL_G, 10);
  IS(fake_broker.sent.size(), 0);
}

// ---- What it takes ----

static void test_a_setting() {
  Wired b;
  b.ready();
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1690);
  SAME(kept("settings/box_g/set"), "");
  SAME(outcome(), "ok");
  IS(times("result"), 1);
  IS(json("stats")["box_g"].as<int>(), 1690);
  // The topic is emptied first, then the answer, then how it is now.
  IS(place("settings/box_g/set") < place("result"), true);
  IS(place("result") < place("stats"), true);
}
static void test_every_setting() {
  Wired b;
  b.ready();
  b.ask("settings/litter_full_kg/set", "4.6");
  b.ask("settings/deep_clean_days/set", "21");
  b.ask("settings/box_g/set", "0");
  b.ask("settings/classification_g/set", "5.5");
  b.run(LEVEL_G, 3);
  NEAR(b.full.state, 4.6, 0.001);
  IS(b.interval.state, 21);
  IS(b.box_g.state, 0);
  NEAR(b.threshold.state, 5.5, 0.001);
  IS(times("result"), 4);
}
static void test_a_refused_command() {
  Wired b;
  b.ready();
  b.ask("settings/box_g/set", "99999");
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, BOX_G);
  SAME(kept("settings/box_g/set"), "");
  IS(json("result")["ok"].as<bool>(), false);
  IS(json("result")["payload"].as<int>(), 99999);
}
static void test_in_flash_before_the_topic_is_emptied() {
  Wired b;
  b.ready();
  b.client.full = true;  // it can't be emptied yet
  b.ask("cats/Luna/set", R"({"kg":4.2})");
  b.run(LEVEL_G, 0.2);
  SAME(kept("cats/Luna/set").empty() ? "emptied" : "kept", "kept");
  power_cut();
  Wired again;
  NEAR(again.box.cat_weight(0), 4.2, 0.001);
}
static void test_a_scoop() {
  Wired b;
  b.ready();
  b.visit_of_luna(60);
  b.run(LEVEL_G + 20, 5);
  b.ask("actions/scoop/run", at(now() - 2));
  b.run(LEVEL_G + 20, 10);
  SAME(outcome(), "ok");
  IS(json("stats")["waste_g"].as<int>(), 0);
}
static void test_a_scoop_with_a_cat_in_it() {
  Wired b;
  b.ready();
  b.visit_of_luna(60);
  const time_t scooped = now();
  b.run(LEVEL_G + 60 + CAT_G, 5);
  b.ask("actions/scoop/run", at(scooped));
  b.run(LEVEL_G + 60 + CAT_G + 40, 1);
  b.run(LEVEL_G + 60 + CAT_G, 9);
  SAME(outcome(), "none");
  SAME(kept("actions/scoop/run"), at(scooped));
  // Another setting doesn't wait for it.
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G + 60 + CAT_G, 2);
  SAME(outcome(), "ok");
  b.run(LEVEL_G + 120, 30);
  SAME(outcome(), "A cat may have been in since then");
  SAME(kept("actions/scoop/run"), "");
  NEAR(b.waste.state, 120, 5);
}
static void test_withdrawn_while_it_waited() {
  Wired b;
  b.ready();
  b.run(LEVEL_G + CAT_G, 5);
  b.ask("cats/Luna/set", R"({"remove":true})");
  b.run(LEVEL_G + CAT_G, 2);
  b.ask("cats/Luna/set", "");
  b.run(LEVEL_G, 30);
  IS(b.box.cat_place("Luna"), 0);
  SAME(outcome(), "none");
}
static void test_replaced_while_it_waited() {
  Wired b;
  b.ready();
  b.run(LEVEL_G + CAT_G, 5);
  b.ask("cats/Luna/set", R"({"kg":4})");
  b.ask("cats/Luna/set", R"({"kg":5})");
  b.run(LEVEL_G, 30);
  NEAR(b.box.cat_weight(0), 5, 0.001);
  IS(times("result"), 1);
}
static void test_a_new_cat() {
  Wired b;
  b.ready();
  b.ask("actions/add_cat/run", R"({"name":"Kitten","kg":1.4})");
  b.run(LEVEL_G, 3);
  SAME(outcome(), "ok");
  NEAR(json("stats")["cats"]["Kitten"]["kg"].as<double>(), 1.4, 0.001);
  // It is there already, so that is done too.
  b.ask("actions/add_cat/run", R"({"name":"Kitten","kg":2})");
  b.run(LEVEL_G, 3);
  SAME(outcome(), "ok");
  NEAR(b.box.cat_weight(1), 1.4, 0.001);
  b.ask("cats/Kitten/set", R"({"name":"Tom"})");
  b.run(LEVEL_G, 3);
  IS(b.box.cat_place("Tom"), 1);
  b.ask("cats/Tom/set", R"({"remove":true})");
  b.run(LEVEL_G, 3);
  SAME(outcome(), "ok");
  IS(json("stats")["cats"].size(), 1);
}
static void test_a_cat_is_in_flash_before_the_answer() {
  Wired b;
  b.ready();
  b.ask("actions/add_cat/run", R"({"name":"Kitten","kg":1.4})");
  for (int i = 0; i < 500 && times("result") == 0; i++) b.step();
  IS(times("result"), 1);
  power_cut();
  Wired again;
  IS(again.box.cat_place("Kitten"), 1);
}
static void test_a_name_the_box_refuses() {
  Wired b;
  b.ready();
  b.ask("actions/add_cat/run", R"({"name":"A/B"})");
  b.run(LEVEL_G, 3);
  SAME(outcome(), "The name can't have quotes, line breaks or any of \\ / + #");
}
static void test_a_deep_clean() {
  Wired b;
  b.ready();
  const time_t then = now() - 86400;
  b.ask("actions/deep_clean/run", at(then));
  b.run(LEVEL_G, 3);
  SAME(outcome(), "ok");
  IS(b.box.litter_changed(), then);
}
static void test_waits_for_the_clock() {
  Wired b;
  b.ready();
  fake_clock_set = false;
  b.ask("actions/deep_clean/run", at(1798000000));
  b.run(LEVEL_G, 5);
  SAME(outcome(), "none");
  fake_clock_set = true;
  b.run(LEVEL_G, 5);
  SAME(outcome(), "ok");
}

// ---- Twice ----

static void test_a_command_that_comes_again() {
  Wired b;
  b.ready();
  b.client.lose_empty = true;
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 1);
  b.client.disconnect();
  b.client.lose_empty = false;
  b.box_g.change(1800);  // on the box, since
  SAME(kept("settings/box_g/set"), "1690");
  b.client.connect();
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1800);
  SAME(kept("settings/box_g/set"), "");
  IS(times("result"), 1);
}
static void test_a_command_that_comes_again_after_a_power_cut() {
  {
    Wired b;
    b.ready();
    b.client.lose_empty = true;
    b.ask("settings/box_g/set", "1690");
    b.run(LEVEL_G, 1);
    b.box_g.change(1800);
    global_preferences->sync();
  }
  power_cut();
  fake_broker.sent.clear();
  Wired b;
  b.run(LEVEL_G, 20);
  b.client.connect();
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1800);
  SAME(kept("settings/box_g/set"), "");
  IS(times("result"), 0);
}
static void test_the_same_again_on_purpose() {
  Wired b;
  b.ready();
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 3);
  b.box_g.change(1800);
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1690);
  IS(times("result"), 2);
}
static void test_its_own_empty_message_was_missed() {
  Wired b;
  b.ready();
  b.client.deaf = true;
  b.client.arrives(ROOT + "x", "", false);
  b.client.deaf = false;
  b.ask("settings/box_g/set", "1690");
  b.client.loop();
  b.client.deaf = true;  // from here it hears nothing
  b.run(LEVEL_G, 1);
  SAME(kept("settings/box_g/set"), "");
  IS(b.mqtt.is_busy(), true);
  b.client.disconnect();
  b.client.deaf = false;
  b.client.connect();
  b.run(LEVEL_G, 15);
  IS(b.mqtt.is_busy(), false);
  b.box_g.change(1800);
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1690);
}
static void test_a_newer_command_crosses_the_empty_message() {
  Wired b;
  b.ready();
  b.run(LEVEL_G + CAT_G, 5);  // so that the second has to wait
  b.ask("settings/box_g/set", "1690");
  b.client.loop();
  b.mqtt.loop();  // done, and the topic emptied; that comes back after this:
  b.ask("cats/Luna/set", R"({"kg":4})");
  b.run(LEVEL_G + CAT_G, 1);
  b.run(LEVEL_G, 30);
  NEAR(b.box.cat_weight(0), 4, 0.001);
  b.ask("settings/box_g/set", "1700");
  b.client.loop();
  b.mqtt.loop();
  b.ask("settings/box_g/set", "1710");
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1710);
}
/** The empty message of the first must not withdraw the second. */
static void test_a_newer_command_that_has_to_wait() {
  Wired b;
  b.ready();
  b.ask("cats/Luna/set", R"({"kg":4.5})");
  b.run(LEVEL_G, 5);
  b.ask("cats/Luna/set", R"({"kg":4.6})");
  b.client.loop();
  b.client.arrives(ROOT + "cats/Luna/set", R"({"kg":4.7})", true);  // before the box empties it
  for (int i = 0; i < 3; i++) b.box.loop(), b.mqtt.loop();
  b.run(LEVEL_G + CAT_G, 5);
  b.run(LEVEL_G, 30);
  NEAR(b.box.cat_weight(0), 4.7, 0.001);
  SAME(kept("cats/Luna/set"), "");
}
static void test_a_newer_command_while_the_old_topic_cannot_be_emptied() {
  Wired b;
  b.ready();
  b.client.full = true;
  b.ask("cats/Luna/set", R"({"kg":4.5})");
  b.run(LEVEL_G, 1);
  NEAR(b.box.cat_weight(0), 4.5, 0.001);
  b.run(LEVEL_G + CAT_G, 5);
  b.ask("cats/Luna/set", R"({"kg":4.6})");
  b.run(LEVEL_G + CAT_G, 1);
  b.client.full = false;
  b.run(LEVEL_G + CAT_G, 2);
  SAME(kept("cats/Luna/set"), R"({"kg":4.6})");  // waiting
  b.run(LEVEL_G, 30);
  NEAR(b.box.cat_weight(0), 4.6, 0.001);
  SAME(kept("cats/Luna/set"), "");
}
static void test_a_repeat_of_what_could_not_be_emptied_for_long() {
  Wired b;
  b.ready();
  b.client.full = true;
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 20);
  b.client.disconnect();
  b.client.full = false;
  b.box_g.change(1800);
  b.client.connect();
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1800);
  IS(times("result"), 1);
}
static void test_stats_again_after_reconnecting() {
  Wired b;
  b.ready();
  b.client.disconnect();
  fake_broker.kept.clear();  // the broker restarted
  b.client.connect();
  b.run(LEVEL_G, 1.5);
  IS(times("stats"), 1);
}
static void test_a_deep_clean_before_the_last_one() {
  Wired b;
  b.ready();
  const time_t last = now() - 86400;
  b.box.reset_deep_clean(last);
  b.ask("actions/deep_clean/run", at(last - 86400));
  b.run(LEVEL_G, 3);
  SAME(outcome(), "ok");
  IS(b.box.litter_changed(), last);
}
static void test_withdrawn_while_disconnected() {
  Wired b;
  b.ready();
  b.run(LEVEL_G + CAT_G, 5);
  b.ask("cats/Luna/set", R"({"remove":true})");
  b.run(LEVEL_G + CAT_G, 1);
  b.client.disconnect();
  b.ask("cats/Luna/set", "");
  b.run(LEVEL_G, 30);
  IS(b.box.cat_place("Luna"), 0);
  b.client.connect();
  b.run(LEVEL_G, 5);
  IS(b.box.cat_place("Luna"), 0);
}
static void test_may_sleep_while_a_command_waits_on_the_broker() {
  Wired b;
  b.ready();
  b.run(LEVEL_G, 15);
  fake_clock_set = false;
  b.ask("actions/deep_clean/run", at(1798000000));
  b.run(LEVEL_G, 1);
  IS(b.mqtt.is_busy(), false);
  SAME(kept("actions/deep_clean/run"), at(1798000000));
}
static void test_kept_from_sleeping_while_something_is_left() {
  Wired b;
  b.ready();
  b.run(LEVEL_G, 15);
  IS(b.mqtt.is_busy(), false);
  b.ask("settings/box_g/set", "1690");
  b.client.loop();
  IS(b.mqtt.is_busy(), true);
  b.run(LEVEL_G, 3);
  IS(b.mqtt.is_busy(), false);
}

// ---- Calibrating. In counts: a kg is 50,000. ----

static constexpr float ZERO = 1e8f, KG = 5e7f;
static void test_calibrating() {
  Wired b;
  auto still = [&](float level, float s) {
    for (int i = 0; i < s * 10; i++) b.run(level + (i % 2 ? 5e4f : -5e4f), 0.1);
  };
  still(ZERO, 5);
  b.client.connect();
  b.ask("actions/calibrate_tare/run", at(now()), false);
  still(ZERO, 2);
  SAME(outcome(), "none");  // not before it is over
  JsonDocument live;
  deserializeJson(live, fake_broker.sent[place("live", true)].payload);
  SAME(live["calibration"].as<std::string>(), "taring");
  still(ZERO, 6);
  SAME(outcome(), "ok");
  still(ZERO + 5 * KG, 5);
  b.ask("actions/calibrate_weight/run", "{\"at\":" + std::to_string(now()) + ",\"kg\":5}", false);
  still(ZERO + 5 * KG, 2);
  b.client.disconnect();  // the answer waits
  still(ZERO + 5 * KG, 8);
  IS(b.box.calibration().valid(), true);
  fake_broker.kept.erase(ROOT + "result");
  b.client.connect();
  still(ZERO + 5 * KG, 2);
  SAME(outcome(), "ok");
  SAME(json("result")["topic"].as<std::string>(), "actions/calibrate_weight/run");
}
static void test_the_same_step_tapped_twice() {
  Wired b;
  auto still = [&](float s) {
    for (int i = 0; i < s * 10; i++) b.run(ZERO + (i % 2 ? 5e4f : -5e4f), 0.1);
  };
  still(5);
  b.client.connect();
  b.ask("actions/calibrate_tare/run", at(now()), false);
  still(1);
  b.ask("actions/calibrate_tare/run", at(now()), false);
  still(1);
  SAME(outcome(), "The last step isn't finished yet");
  still(6);
  SAME(outcome(), "ok");
  SAME(b.box.calibration_state(), "tared");
}
static void test_a_calibration_that_fails() {
  Wired b;
  b.run(ZERO, 5);
  b.client.connect();
  b.ask("actions/calibrate_tare/run", at(now()), false);
  for (int i = 0; i < 200; i++) b.run(ZERO + (i % 2 ? 5e6f : -5e6f), 0.1);
  IS(json("result")["ok"].as<bool>(), false);
  IS(outcome().size() > 10, true);
}
static void test_old_calibration_commands() {
  Wired b;
  b.run(ZERO, 5);
  b.ask("actions/calibrate_tare/run", at(now() - 60));
  b.client.connect();
  b.run(ZERO, 3);
  IS(json("result")["ok"].as<bool>(), false);
  SAME(kept("actions/calibrate_tare/run"), "");
  IS(b.box.calibrating(), false);
}

// ---- And the rest ----

static void test_only_visits_go_out_at_qos_1() {
  Wired b;
  b.ready();
  b.ask("settings/box_g/set", "1690");
  b.visit_of_luna(60);
  for (const Sent &s : fake_broker.sent) IS(s.qos, 0);
}
static void test_many_commands_at_once() {
  Wired b;
  b.ready();
  b.run(LEVEL_G + CAT_G, 5);
  for (int i = 0; i < 40; i++) b.ask("cats/" + std::to_string(i) + "/set", R"({"remove":true})");
  b.run(LEVEL_G + CAT_G, 1);
  b.run(LEVEL_G, 30);
  // All are dealt with: what found no place is still on the broker, for the next connection.
  for (int i = 0; i < 3; i++) b.client.disconnect(), b.client.connect(), b.run(LEVEL_G, 15);
  for (int i = 0; i < 40; i++) SAME(kept("cats/" + std::to_string(i) + "/set"), "");
}

static void test_the_connection_dies_unnoticed() {
  Wired b;
  b.ready();
  b.client.lose_empty = true;
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 25);  // until the keepalive notices
  b.client.disconnect();
  b.client.lose_empty = false;
  b.box_g.change(1800);
  b.client.connect();
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1800);
  IS(times("result"), 1);
}
/** The broker lets go of it with the empty message for the one before. */
static void test_a_waiting_command_is_put_back_on_the_broker() {
  Wired b;
  b.ready();
  const time_t first = now() - 86400, second = first + 3600;
  b.ask("actions/deep_clean/run", at(first));
  b.client.loop();
  b.ask("actions/deep_clean/run", at(second));  // not read yet
  b.mqtt.loop();
  IS(b.box.litter_changed(), first);
  fake_clock_set = false;
  b.run(LEVEL_G, 2);
  SAME(kept("actions/deep_clean/run"), at(second));
  b.client.disconnect();
  fake_clock_set = true;
  b.run(LEVEL_G, 2);
  b.client.connect();
  b.run(LEVEL_G, 3);
  IS(b.box.litter_changed(), second);
  SAME(kept("actions/deep_clean/run"), "");
}
static void test_replaced_on_the_broker_before_it_was_emptied() {
  Wired b;
  b.ready();
  b.client.full = true;
  b.ask("cats/Luna/set", R"({"kg":4.5})");
  b.run(LEVEL_G, 1);
  b.client.disconnect();
  b.client.full = false;
  b.ask("cats/Luna/set", R"({"kg":4.6})");
  b.run(LEVEL_G + CAT_G, 5);
  b.client.connect();
  b.run(LEVEL_G + CAT_G, 2);
  SAME(kept("cats/Luna/set"), R"({"kg":4.6})");
  b.run(LEVEL_G, 30);
  NEAR(b.box.cat_weight(0), 4.6, 0.001);
  SAME(kept("cats/Luna/set"), "");
}
static void test_three_in_a_row() {
  Wired b;
  b.ready();
  b.ask("settings/box_g/set", "1600");
  b.client.loop();
  b.ask("settings/box_g/set", "1610");
  b.mqtt.loop();        // 1600 is done
  b.client.loop_one();  // 1610 is read, before the empty message for 1600
  b.ask("settings/box_g/set", "1620");
  b.mqtt.loop();  // 1610 is done
  b.run(LEVEL_G, 3);
  IS(b.box_g.state, 1620);
  IS(times("result"), 3);
}
/** A third could still be wiped by the empty message for the second. */
static void test_no_sleep_until_every_empty_message_is_back() {
  Wired b;
  b.ready();
  b.run(LEVEL_G, 15);
  b.ask("settings/box_g/set", "1600");
  b.client.loop();
  b.ask("settings/box_g/set", "1610");
  b.mqtt.loop();
  b.client.loop_one();
  b.mqtt.loop();
  b.client.loop_one();  // the one for 1600
  IS(b.mqtt.is_busy(), true);
  b.client.loop_one();
  IS(b.mqtt.is_busy(), false);
}
static void test_may_sleep_while_the_broker_is_away() {
  Wired b;
  b.ready();
  b.client.full = true;
  b.ask("settings/box_g/set", "1690");
  b.run(LEVEL_G, 1);
  IS(b.mqtt.is_busy(), true);
  b.client.disconnect();
  b.run(LEVEL_G, 1);
  IS(b.mqtt.is_busy(), false);
}
static void test_remembered_in_flash_at_once() {
  {
    Wired b;
    b.ready();
    b.client.lose_empty = true;
    b.ask("settings/box_g/set", "1690");
    b.client.loop();
    b.mqtt.loop();
  }
  power_cut();
  fake_broker.sent.clear();
  Wired b;
  b.run(LEVEL_G, 20);
  b.client.connect();
  b.run(LEVEL_G, 3);
  IS(times("result"), 0);
  SAME(kept("settings/box_g/set"), "");
}
static void test_withdrawn_soon_after_reconnecting() {
  Wired b;
  b.ready();
  b.client.lose_empty = true;
  b.ask("cats/Luna/set", R"({"kg":4.5})");
  b.run(LEVEL_G, 1);
  b.client.disconnect();
  b.client.lose_empty = false;
  b.ask("cats/Luna/set", R"({"remove":true})");
  b.run(LEVEL_G + CAT_G, 5);
  b.client.connect();
  b.run(LEVEL_G + CAT_G, 2);
  b.ask("cats/Luna/set", "");
  b.run(LEVEL_G, 30);
  IS(b.box.cat_place("Luna"), 0);
}
static void test_a_power_cut_at_every_write() {
  for (int writes = 0; writes < 6; writes++) {
    fake_broker = {};
    fake_flash = {};
    {
      Wired b;
      b.ready();
      b.run(LEVEL_G, 70);
      b.client.full = true;
      b.ask("cats/Luna/set", R"({"kg":4.2})");
      fake_flash.power_for = writes;
      b.client.loop();
      b.mqtt.loop();
    }
    power_cut();
    Wired again;
    again.run(LEVEL_G, 20);
    again.client.connect();
    again.run(LEVEL_G, 5);
    NEAR(again.box.cat_weight(0), 4.2, 0.001);
    SAME(kept("cats/Luna/set"), "");
  }
}

int main() {
  const Test tests[] = {
      T(says_everything_on_connecting), T(live_every_second_and_not_kept),
      T(stats_only_with_news_or_every_five_minutes), T(a_visit), T(a_visit_record_waits_for_the_broker), T(says_nothing_without_a_connection), T(a_setting),
      T(every_setting), T(a_refused_command), T(in_flash_before_the_topic_is_emptied), T(a_scoop),
      T(a_scoop_with_a_cat_in_it), T(withdrawn_while_it_waited), T(replaced_while_it_waited), T(a_new_cat),
      T(a_cat_is_in_flash_before_the_answer), T(a_name_the_box_refuses), T(a_deep_clean), T(waits_for_the_clock),
      T(a_command_that_comes_again), T(a_command_that_comes_again_after_a_power_cut), T(the_same_again_on_purpose),
      T(its_own_empty_message_was_missed), T(a_newer_command_crosses_the_empty_message),
      T(kept_from_sleeping_while_something_is_left), T(a_newer_command_that_has_to_wait),
      T(withdrawn_while_disconnected), T(a_newer_command_while_the_old_topic_cannot_be_emptied),
      T(a_repeat_of_what_could_not_be_emptied_for_long), T(stats_again_after_reconnecting),
      T(a_deep_clean_before_the_last_one), T(the_same_step_tapped_twice), T(may_sleep_while_a_command_waits_on_the_broker), T(calibrating), T(a_calibration_that_fails),
      T(old_calibration_commands), T(only_visits_go_out_at_qos_1), T(many_commands_at_once),
      T(the_connection_dies_unnoticed), T(a_waiting_command_is_put_back_on_the_broker),
      T(replaced_on_the_broker_before_it_was_emptied), T(three_in_a_row), T(no_sleep_until_every_empty_message_is_back), T(may_sleep_while_the_broker_is_away),
      T(remembered_in_flash_at_once), T(withdrawn_soon_after_reconnecting),
      T(a_power_cut_at_every_write)};
  return run_tests(tests);
}
