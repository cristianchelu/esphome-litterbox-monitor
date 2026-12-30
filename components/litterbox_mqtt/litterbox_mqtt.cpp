#include "litterbox_mqtt.h"

#include <algorithm>

#include <esp_app_desc.h>

#include "esphome/core/application.h"
#include "esphome/core/log.h"
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

namespace esphome::litterbox {

static const char *const TAG = "litterbox.mqtt";

static constexpr uint32_t HEARTBEAT_S = 300;
static constexpr uint32_t LOOK_MS = 2000;  // for news to put in `stats`
static constexpr uint32_t LIVE_MS = 1000;
/** This long after connecting, what the broker kept has come. */
static constexpr uint32_t SETTLED_MS = 10000;
/** More than there are topics, with five cats. */
static constexpr size_t MAX_TASKS = 16;

LitterboxMqtt::LitterboxMqtt(Litterbox *box, mqtt::MQTTClientComponent *client, const std::string &topic)
    : box_(box), client_(client), root_(topic + "/"), visit_topic_(topic + "/visit/last") {
  box->set_visit_sink([this](const char *data, size_t len) {
    return this->client_->publish(this->visit_topic_.c_str(), data, len, 0, true);
  });
}

void LitterboxMqtt::setup() {
  this->repeats_.load();
  const uint8_t *sha = esp_app_get_description()->app_elf_sha256;
  snprintf(this->fw_, sizeof(this->fw_), "%02x%02x%02x%02x", sha[0], sha[1], sha[2], sha[3]);

  this->client_->set_on_connect([this](bool) { this->on_connect_(); });
  for (const char *filter : {"settings/+/set", "cats/+/set", "actions/+/run"})
    this->client_->subscribe(this->root_ + filter, [this](const auto &topic, const auto &payload) {
      std::string_view key{topic.c_str(), topic.size()};
      key.remove_prefix(std::min(this->root_.size(), key.size()));
      this->on_message_(key, {payload.c_str(), payload.size()});
    });
}

void LitterboxMqtt::on_connect_() {
  this->box_->send_visits();
  this->repeats_ms_ = millis();
  this->emptied_.clear();
  this->stats_sent_ = false;
}

void LitterboxMqtt::loop() {
  // What hasn't begun could be withdrawn unheard. The broker sends it again if not.
  if (!this->client_->is_connected())
    std::erase_if(this->tasks_, [](const Task &task) { return task.step == Step::JUDGE; });
  for (size_t i = 0; i < this->tasks_.size();) {
    if (this->work_(this->tasks_[i]))
      this->tasks_.erase(this->tasks_.begin() + i);
    else
      i++;
  }
  if (!this->client_->is_connected()) return;

  const uint32_t now = millis();
  const bool emptying =
      std::any_of(this->tasks_.begin(), this->tasks_.end(), [](const Task &task) { return task.step == Step::EMPTY; });
  // An empty message that doesn't come back: a dead connection, which takes some keepalives to be noticed.
  const uint32_t wait = this->emptied_.empty() ? SETTLED_MS : 3 * this->keepalive_ms_;
  if ((this->repeats_.value.waiting() || !this->emptied_.empty()) && !emptying && now - this->repeats_ms_ >= wait) {
    this->emptied_.clear();
    this->repeats_.value.clear();
    this->repeats_.save();
  }
  if (now - this->live_ms_ >= LIVE_MS) this->send_live_();
  if (!this->stats_sent_ || now - this->looked_ms_ >= LOOK_MS) this->send_stats_();
}

bool LitterboxMqtt::is_busy() const {
  const bool connected = this->client_->is_connected();
  if (connected && (this->repeats_.value.waiting() || !this->emptied_.empty())) return true;
  return std::any_of(this->tasks_.begin(), this->tasks_.end(),
                     [&](const Task &task) { return !task.waits && (connected || task.step < Step::EMPTY); });
}

// ---------------------------------------------------------------------------
// What it takes

void LitterboxMqtt::on_empty_(std::string_view topic) {
  const auto own = std::find(this->emptied_.begin(), this->emptied_.end(), topic);
  const bool is_own = own != this->emptied_.end();
  if (is_own) this->emptied_.erase(own);
  this->repeats_.value.emptied(topic);
  this->repeats_.save();

  const auto waiting = std::find_if(this->tasks_.begin(), this->tasks_.end(), [&](const Task &task) {
    return task.topic == topic && task.step == Step::JUDGE;
  });
  if (waiting == this->tasks_.end()) return;
  if (is_own)  // meant for the one before, but the broker has let go of this one too: back with it
    this->publish_(this->root_ + waiting->topic, waiting->payload.data(), waiting->payload.size(), true);
  else  // somebody withdraws it
    this->tasks_.erase(waiting);
}

void LitterboxMqtt::on_message_(std::string_view topic, std::string_view payload) {
  if (payload.empty()) return this->on_empty_(topic);
  const auto begun = [&](Step step) {
    return std::find_if(this->tasks_.begin(), this->tasks_.end(),
                        [&](const Task &task) { return task.topic == topic && task.step == step; });
  };
  const auto waiting = begun(Step::JUDGE);
  const std::string_view kept = payload.substr(0, COMMAND_LEN);

  Task task;
  task.topic = topic;
  task.payload = kept;
  if (this->repeats_.value.done(topic, kept.data(), kept.size())) {
    if (begun(Step::EMPTY) != this->tasks_.end()) return;
    task.step = Step::EMPTY;
    task.answered = true;
  } else {
    task.command = read_command(topic, payload.data(), payload.size());
  }
  if (waiting != this->tasks_.end()) {
    *waiting = std::move(task);
  } else if (this->tasks_.size() < MAX_TASKS) {
    this->tasks_.push_back(std::move(task));
  } else {
    ESP_LOGW(TAG, "Too many commands at once: %s waits for the next connection", task.topic.c_str());
  }
}

bool LitterboxMqtt::work_(Task &task) {
  if (task.step == Step::JUDGE) this->judge_(task);
  if (task.step == Step::CALIBRATE && !this->box_->calibrating()) this->finish_(task, this->box_->calibration_error());
  if (task.step == Step::SAVE && !this->box_->cats_changing()) this->finish_(task, "");
  if (task.step == Step::EMPTY) {
    if (!this->publish_(this->root_ + task.topic, "", 0, true)) return false;
    this->emptied_.push_back(task.topic);
    this->repeats_ms_ = millis();
    if (task.answered) return true;
    task.step = Step::ANSWER;
  }
  if (task.step != Step::ANSWER) return false;
  const std::string result = result_json(task.topic, task.command, task.error, this->box_->now());
  return this->publish_(this->root_ + "result", result.data(), result.size(), true);
}

void LitterboxMqtt::judge_(Task &task) {
  const Command &c = task.command;
  BoxNow box;
  box.clock = this->box_->now();
  box.in_use = this->box_->in_use();
  box.cat_in_since = c.ask == Ask::SCOOP && this->box_->cat_in_since(c.at);
  box.last_deep_clean = this->box_->litter_changed();
  box.tared = this->box_->calibration_tared();
  box.calibrating = this->box_->calibrating();
  box.knows_cat = this->box_->cat_place(c.cat) >= 0;
  box.knows_new_name = this->box_->cat_place(c.new_name) >= 0;

  const Answer answer = judge(c, box);
  task.waits = answer.verdict == Verdict::WAIT;
  switch (answer.verdict) {
    case Verdict::WAIT: return;
    case Verdict::DO: return this->begin_(task);
    case Verdict::DONE: return this->finish_(task, "");
    case Verdict::REFUSE: return this->finish_(task, answer.error);
  }
}

void LitterboxMqtt::begin_(Task &task) {
  const Command &c = task.command;
  Litterbox *box = this->box_;
  ESP_LOGI(TAG, "Doing %s", task.topic.c_str());
  switch (c.ask) {
    case Ask::LITTER_FULL_KG: box->full_litter_weight()->change(c.value); break;
    case Ask::DEEP_CLEAN_DAYS: box->litter_change_interval()->change(c.value); break;
    case Ask::BOX_G: box->empty_box_weight()->change(c.value); break;
    case Ask::CLASSIFICATION_G: box->classification_threshold()->change(c.value); break;

    case Ask::CAT_KG: box->set_cat_weight(box->cat_place(c.cat), c.value); break;
    case Ask::RENAME_CAT: box->rename_cat(c.cat, c.new_name); break;
    case Ask::REMOVE_CAT: box->remove_cat(c.cat); break;
    case Ask::ADD_CAT: box->add_cat(c.cat, c.value); break;

    case Ask::SCOOP: box->reset_clean(); break;
    case Ask::DEEP_CLEAN: box->reset_deep_clean(c.at); break;

    case Ask::CALIBRATE_TARE:
      box->calibrate_tare();
      task.step = Step::CALIBRATE;
      return;
    case Ask::CALIBRATE_WEIGHT:
      box->calibrate_weight(c.value);
      task.step = Step::CALIBRATE;
      return;

    case Ask::NOTHING:
    case Ask::REFUSED: break;
  }
  const bool cats = c.ask == Ask::CAT_KG || c.ask == Ask::RENAME_CAT || c.ask == Ask::REMOVE_CAT || c.ask == Ask::ADD_CAT;
  if (cats && *box->cat_error()) return this->finish_(task, box->cat_error());
  task.step = Step::SAVE;
}

void LitterboxMqtt::finish_(Task &task, const char *error) {
  if (*error) ESP_LOGW(TAG, "%s: %s", task.topic.c_str(), error);
  task.error = error;
  task.step = Step::EMPTY;
  // In flash one after the other: a power cut in between only has it done again.
  this->box_->save_now();
  this->repeats_.value.remember(task.topic, task.payload.data(), task.payload.size());
  this->repeats_.save();
  this->box_->save_now();
}

// ---------------------------------------------------------------------------
// What it says

static VisitStats visit_stats(const VisitSummary &visit) {
  return {visit.at, visit.cat[0] ? visit.cat.data() : nullptr, visit.type, visit.duration_s};
}
static MaintenanceStats maintenance_stats(const MaintenanceSummary &maintenance) {
  MaintenanceStats stats{maintenance.at, maintenance.type, {}};
  if (!std::isnan(maintenance.added_g)) stats.added_g = maintenance.added_g;
  return stats;
}

void LitterboxMqtt::send_stats_() {
  const uint32_t now = millis();
  this->looked_ms_ = now;

  const BoxStatus box = this->box_->status();
  Stats s;
  s.name = App.get_friendly_name().c_str();
  s.project = App.get_name().c_str();
  s.fw = this->fw_;
  s.power = "mains";
  s.at = this->box_->now();
  s.heartbeat_s = HEARTBEAT_S;
  s.pending = this->box_->unsent_visits();
  s.waste_g = box.waste_g;
  s.visits_since_clean = box.visits_since_clean;
  s.litter_kg = box.litter_kg;
  s.litter_full_kg = box.litter_full_kg;
  s.deep_clean_days = box.deep_clean_days;
  s.deep_clean_due = box.deep_clean_due;
  s.box_g = box.box_g;
  s.classification_g = box.classification_g;
  s.scale_kg = box.scale_kg;
  s.box_state = box.box_state;
  s.base_unstable = box.base_unstable;
  s.zero_drift_g = box.zero_drift_g;
  s.calibrated_at = this->box_->calibration().at;
#ifdef USE_WIFI
  s.rssi = wifi::global_wifi_component->wifi_rssi();
#endif
  s.match_tolerance = Litterbox::match_tolerance();
  for (size_t i = 0; i < MAX_CATS; i++)
    s.cats[i] = {this->box_->cat_name(i), this->box_->cat_weight(i), box.visits_today[i], box.pees_today[i],
                 box.poops_today[i]};
  s.last_visit = visit_stats(box.last_visit);
  s.last_maintenance = maintenance_stats(box.last_maintenance);
  s.measured_box_g = box.measured_box_g;
  s.wobble_g = box.wobble_g;
  s.uptime_s = (uint32_t) (millis_64() / 1000);

  const Message message = stats_json(this->buf_, sizeof(this->buf_), s);
  if (message.len == 0) {
    ESP_LOGE(TAG, "The stats don't fit");
    return;
  }
  if (this->stats_sent_ && message.fingerprint == this->fingerprint_ && now - this->stats_ms_ < HEARTBEAT_S * 1000)
    return;
  if (!this->publish_(this->root_ + "stats", this->buf_, message.len, true)) return;
  this->stats_sent_ = true;
  this->stats_ms_ = now;
  this->fingerprint_ = message.fingerprint;
}

void LitterboxMqtt::send_live_() {
  this->live_ms_ = millis();
  const BoxStatus box = this->box_->status();
  Live live;
  live.kg = box.scale_kg;
  live.litter_kg = box.litter_now_kg;
  live.cat_inside = box.cat_inside;
  live.box_state = box.box_state;
  live.still = box.still;
  live.calibration = this->box_->calibration_state();
  const size_t len = live_json(this->buf_, LIVE_LEN, live);
  if (len) this->publish_(this->root_ + "live", this->buf_, len, false);
}

/** At QoS 0. QoS 1 is left to the visits, whose delivery ESPHome can confirm one at a time. */
bool LitterboxMqtt::publish_(const std::string &topic, const char *data, size_t len, bool retain) {
  return this->client_->is_connected() && this->client_->publish(topic.c_str(), data, len, 0, retain);
}

}  // namespace esphome::litterbox
