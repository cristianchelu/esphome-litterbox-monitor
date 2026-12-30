#pragma once
// What the box is asked over MQTT: docs/MQTT.md, "What the box takes". Free of
// ESPHome, so it runs on a computer (tools/mqtt_test).
//
//   read_command()  what a message asks, or why it can't be
//   judge()         whether to do it now
//   result_json()   what to answer once it is done or refused
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <string>
#include <string_view>

#include <ArduinoJson.h>

namespace esphome::litterbox {

enum class Ask : uint8_t {
  NOTHING,  // an emptied topic
  REFUSED,  // it can't be read, or never done: see error
  LITTER_FULL_KG,
  DEEP_CLEAN_DAYS,
  BOX_G,
  CLASSIFICATION_G,
  CAT_KG,
  RENAME_CAT,
  REMOVE_CAT,
  ADD_CAT,
  SCOOP,
  DEEP_CLEAN,
  CALIBRATE_TARE,
  CALIBRATE_WEIGHT,
};

struct Command {
  Ask ask{Ask::NOTHING};
  std::string cat, new_name;
  float value{NAN};           // a setting, or kg
  time_t at{0};               // of an action, Unix seconds
  const char *error{""};      // why it is REFUSED
  std::string payload{"null"};  // as `result` repeats it
};

/** The longest payload the box reads. */
static constexpr size_t COMMAND_LEN = 512;

namespace command {

/** Counts what ArduinoJson takes, which stops at the end of the first value. */
struct Reader {
  std::string_view text;
  size_t at{0};
  int read() { return this->at < this->text.size() ? (uint8_t) this->text[this->at++] : -1; }
  size_t readBytes(char *to, size_t n) {
    n = this->text.copy(to, n, this->at);
    this->at += n;
    return n;
  }
};

inline std::string_view trimmed(std::string_view text, const char *blank = " \t\r\n") {
  const size_t first = text.find_first_not_of(blank);
  return first == text.npos ? "" : text.substr(first, text.find_last_not_of(blank) - first + 1);
}

/** Whether it is UTF-8 without control characters, which ArduinoJson writes as they come. */
inline bool can_be_sent(std::string_view text) {
  int more = 0;  // bytes still to come of this character
  for (const uint8_t c : text) {
    if (more > 0) {
      if ((c & 0xC0) != 0x80) return false;
      more--;
    } else if (c >= 0x80) {
      if (c < 0xC2 || c > 0xF4) return false;
      more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
    } else if (c < 0x20) {
      return false;
    }
  }
  return more == 0;
}

/** Takes `start` and `end` off, if there is something in between. */
inline bool between(std::string_view &text, std::string_view start, std::string_view end) {
  if (text.size() <= start.size() + end.size() || !text.starts_with(start) || !text.ends_with(end)) return false;
  text = text.substr(start.size(), text.size() - start.size() - end.size());
  return true;
}

inline void refuse(Command &c, const char *why) {
  c.ask = Ask::REFUSED;
  c.error = why;
}

/** Takes a number within its limits, or refuses. */
inline bool number(Command &c, JsonVariantConst from, double low, double high, const char *error) {
  const double value = from.as<double>();
  if (!from.is<double>() || !(value >= low && value <= high)) {
    refuse(c, error);
    return false;
  }
  c.value = value;
  return true;
}

inline bool name(Command &c, JsonVariantConst from, std::string &to) {
  // The box takes the spaces off as well.
  if (from.is<const char *>()) to = trimmed(from.as<std::string_view>(), " ");
  if (!to.empty() && to.find('\0') == to.npos) return true;
  refuse(c, "A cat needs a name");
  return false;
}

inline bool time(Command &c, JsonVariantConst from) {
  // Neither seconds since a start nor milliseconds.
  static constexpr double EARLIEST = 1.7e9, LATEST = 1e11;
  const double at = from.as<double>();
  if (!from.is<double>() || !(at >= EARLIEST && at <= LATEST)) {
    refuse(c, "It needs the time in \"at\", in Unix seconds");
    return false;
  }
  c.at = (time_t) at;
  return true;
}

static constexpr const char *const CAT_LIMITS = "The weight must be 0-20 kg (0: not known)";

inline void read_setting(Command &c, std::string_view key, JsonVariantConst value) {
  static constexpr struct {
    std::string_view key;
    Ask ask;
    float low, high;
    bool whole;
    const char *error;
  } SETTINGS[] = {
      {"litter_full_kg", Ask::LITTER_FULL_KG, 0, 20, false, "It must be a number from 0 to 20 kg (0: not set)"},
      {"deep_clean_days", Ask::DEEP_CLEAN_DAYS, 7, 30, true, "It must be a whole number from 7 to 30 days"},
      {"box_g", Ask::BOX_G, 0, 10000, false, "It must be a number from 0 to 10000 g (0: not set)"},
      {"classification_g", Ask::CLASSIFICATION_G, 1, 20, false, "It must be a number from 1 to 20 g"},
  };
  for (const auto &setting : SETTINGS) {
    if (key != setting.key) continue;
    c.ask = setting.ask;
    if (number(c, value, setting.low, setting.high, setting.error) && setting.whole && c.value != std::round(c.value))
      refuse(c, setting.error);
    return;
  }
  refuse(c, "The box has no such setting");
}

inline void read_cat(Command &c, std::string_view cat, JsonObjectConst wish) {
  c.cat = cat;
  const JsonVariantConst kg = wish["kg"], new_name = wish["name"], remove = wish["remove"];
  // One that is null is there, and wrong.
  const bool has_kg = wish["kg"].is<JsonVariantConst>(), has_name = wish["name"].is<JsonVariantConst>();
  const bool has_remove = wish["remove"].is<JsonVariantConst>();
  if (has_kg + has_name + has_remove != 1) return refuse(c, "It takes one of \"kg\", \"name\" and \"remove\"");
  if (has_kg) {
    c.ask = Ask::CAT_KG;
    number(c, kg, 0, 20, CAT_LIMITS);
  } else if (has_name) {
    c.ask = Ask::RENAME_CAT;
    name(c, new_name, c.new_name);
  } else if (remove.is<bool>() && remove.as<bool>()) {
    c.ask = Ask::REMOVE_CAT;
  } else {
    refuse(c, "\"remove\" can only be true");
  }
}

inline void read_action(Command &c, std::string_view key, JsonObjectConst with) {
  if (key == "add_cat") {
    c.ask = Ask::ADD_CAT;
    c.value = 0;
    if (name(c, with["name"], c.cat) && !with["kg"].isNull()) number(c, with["kg"], 0, 20, CAT_LIMITS);
  } else if (key == "scoop") {
    c.ask = Ask::SCOOP;
    time(c, with["at"]);
  } else if (key == "deep_clean") {
    c.ask = Ask::DEEP_CLEAN;
    time(c, with["at"]);
  } else if (key == "calibrate_tare") {
    c.ask = Ask::CALIBRATE_TARE;
    time(c, with["at"]);
  } else if (key == "calibrate_weight") {
    c.ask = Ask::CALIBRATE_WEIGHT;
    if (time(c, with["at"])) number(c, with["kg"], 0.001, 40, "The known weight must be above 0, and 40 kg at most");
  } else {
    refuse(c, "The box can't do that");
  }
}

}  // namespace command

/** `topic` without the box's own root: "settings/box_g/set". */
inline Command read_command(std::string_view topic, const char *payload, size_t len) {
  using namespace command;
  Command c;
  if (len == 0) return c;
  enum { SETTING, CAT, ACTION } kind;
  std::string_view key = topic;
  if (between(key, "settings/", "/set"))
    kind = SETTING;
  else if (between(key, "cats/", "/set") && key.find('/') == key.npos)
    kind = CAT;
  else if (between(key, "actions/", "/run"))
    kind = ACTION;
  else {
    refuse(c, "The box takes nothing there");
    return c;
  }
  if (len > COMMAND_LEN) {
    refuse(c, "The message is too long");
    return c;
  }

  const std::string_view text = trimmed({payload, len});
  Reader reader{text};
  JsonDocument json;
  // ArduinoJson doesn't look at what comes after a value.
  if (deserializeJson(json, reader) || reader.at != text.size()) {
    refuse(c, "It can't be read as JSON");
    return c;
  }
  c.payload.clear();
  serializeJson(json, c.payload);
  if (!can_be_sent(c.payload)) {
    c.payload = "null";
    refuse(c, "It has characters that aren't text");
    return c;
  }

  if (kind == SETTING)
    read_setting(c, key, json);
  else if (!json.is<JsonObject>())
    refuse(c, "It must be a JSON object");
  else if (kind == CAT)
    read_cat(c, key, json.as<JsonObject>());
  else
    read_action(c, key, json.as<JsonObject>());
  return c;
}

/** What judge() goes by. */
struct BoxNow {
  time_t clock{0};             // 0 = not set
  bool in_use{false};          // Litterbox::in_use()
  bool cat_in_since{false};    // Litterbox::cat_in_since(command.at)
  time_t last_deep_clean{0};   // 0 = none known
  bool tared{false};           // the first step of a calibration is done
  bool calibrating{false};     // a step of one is still being weighed
  bool knows_cat{false};       // has one by the name command.cat
  bool knows_new_name{false};  // has one by the name command.new_name
};

enum class Verdict : uint8_t {
  DO,
  DONE,  // it is so already
  WAIT,  // leave it on the broker, and ask again
  REFUSE,
};

struct Answer {
  Verdict verdict;
  const char *error{""};  // why it is refused
};

inline Answer judge(const Command &c, const BoxNow &box) {
  // Clocks differ a little. Not much: a scoop dated ahead of a visit since would lose its waste.
  static constexpr time_t AHEAD_S = 30, STALE_S = 30;
  static constexpr const char *const NO_CAT = "There is no cat with that name";
  const Answer once_free{box.in_use ? Verdict::WAIT : Verdict::DO};
  switch (c.ask) {
    case Ask::NOTHING:
      return {Verdict::DONE};
    case Ask::REFUSED:
      return {Verdict::REFUSE, c.error};
    case Ask::LITTER_FULL_KG:
    case Ask::DEEP_CLEAN_DAYS:
    case Ask::BOX_G:
    case Ask::CLASSIFICATION_G:
      return {Verdict::DO};

    case Ask::CAT_KG:
      return box.knows_cat ? once_free : Answer{Verdict::REFUSE, NO_CAT};
    case Ask::RENAME_CAT:
      if (box.knows_cat) return once_free;
      return box.knows_new_name ? Answer{Verdict::DONE} : Answer{Verdict::REFUSE, NO_CAT};
    case Ask::REMOVE_CAT:
      return box.knows_cat ? once_free : Answer{Verdict::DONE};
    case Ask::ADD_CAT:
      return box.knows_cat ? Answer{Verdict::DONE} : once_free;

    case Ask::SCOOP:
    case Ask::DEEP_CLEAN:
      if (box.clock == 0) return {Verdict::WAIT};
      if (c.at > box.clock + AHEAD_S) return {Verdict::REFUSE, "That time hasn't come yet"};
      if (c.ask == Ask::DEEP_CLEAN) return {box.last_deep_clean >= c.at ? Verdict::DONE : Verdict::DO};
      // Until it is free the box can't tell whether a cat has been in.
      if (box.in_use) return {Verdict::WAIT};
      if (box.cat_in_since) return {Verdict::REFUSE, "A cat may have been in since then"};
      return {Verdict::DO};

    case Ask::CALIBRATE_TARE:
    case Ask::CALIBRATE_WEIGHT:
      if (box.clock == 0) return {Verdict::REFUSE, "The box doesn't know the time yet"};
      if (std::llabs((long long) box.clock - c.at) > STALE_S) return {Verdict::REFUSE, "That was too long ago: try again"};
      if (box.calibrating) return {Verdict::REFUSE, "The last step isn't finished yet"};
      if (c.ask == Ask::CALIBRATE_WEIGHT && !box.tared)
        return {Verdict::REFUSE, "Take everything off and send calibrate_tare first"};
      return {Verdict::DO};
  }
  return {Verdict::REFUSE, "The box can't do that"};
}

/** For `result`. An empty `error`: it worked. `now`: 0 = clock not set. */
inline std::string result_json(std::string_view topic, const Command &c, const char *error, time_t now) {
  JsonDocument json;
  json["topic"] = std::string(topic);
  json["payload"] = serialized(c.payload);
  json["ok"] = !*error;
  if (*error)
    json["error"] = error;
  else
    json["error"] = nullptr;
  if (now)
    json["at"] = (int64_t) now;
  else
    json["at"] = nullptr;
  std::string text;
  serializeJson(json, text);
  return text;
}

}  // namespace esphome::litterbox
