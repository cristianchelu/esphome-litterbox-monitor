#pragma once
// Just enough of ESPHome to run components/litterbox on a computer: time that
// the test moves, and flash that a restart keeps and a power cut may not.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// ---- ESP-IDF ----
typedef enum {
  ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT,
  ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT, ESP_RST_SDIO, ESP_RST_USB, ESP_RST_JTAG, ESP_RST_EFUSE,
  ESP_RST_PWR_GLITCH, ESP_RST_CPU_LOCKUP,
} esp_reset_reason_t;
inline esp_reset_reason_t fake_reset_reason = ESP_RST_POWERON;
inline esp_reset_reason_t esp_reset_reason() { return fake_reset_reason; }

#define ESP_LOG_ANY(tag, ...) \
  do { \
    (void) (tag); \
    if (getenv("VERBOSE")) { \
      printf("    "); \
      printf(__VA_ARGS__); \
      printf("\n"); \
    } \
  } while (0)
#define ESP_LOGE ESP_LOG_ANY
#define ESP_LOGW ESP_LOG_ANY
#define ESP_LOGI ESP_LOG_ANY
#define ESP_LOGD ESP_LOG_ANY
#define ESP_LOGCONFIG ESP_LOG_ANY

// The journal's partition. Without a size there is none: the visits are scored all the same.
using esp_err_t = int;
enum { ESP_OK = 0, ESP_FAIL = -1 };
enum { ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, ESP_PARTITION_MMAP_DATA };
using esp_partition_mmap_handle_t = int;
struct esp_partition_t { uint32_t size; };
inline std::vector<uint8_t> fake_journal;
inline const esp_partition_t *esp_partition_find_first(int, int, const char *) {
  static esp_partition_t part;
  part.size = fake_journal.size();
  return part.size ? &part : nullptr;
}
inline esp_err_t esp_partition_mmap(const esp_partition_t *, size_t, size_t, int, const void **out,
                                    esp_partition_mmap_handle_t *) {
  *out = fake_journal.data();
  return ESP_OK;
}
/** Flash only turns ones into zeros. */
inline esp_err_t esp_partition_write(const esp_partition_t *, size_t at, const void *from, size_t n) {
  for (size_t i = 0; i < n; i++) fake_journal.at(at + i) &= static_cast<const uint8_t *>(from)[i];
  return ESP_OK;
}
inline esp_err_t esp_partition_erase_range(const esp_partition_t *, size_t at, size_t n) {
  std::fill_n(fake_journal.begin() + at, n, 0xFF);
  return ESP_OK;
}
inline uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *, uint32_t) { return crc; }
using TickType_t = uint32_t;
using SemaphoreHandle_t = int *;
using TaskHandle_t = void *;
#define portMAX_DELAY 0xFFFFFFFFu
#define pdTRUE 1
#define pdMS_TO_TICKS(ms) (ms)
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new int; }
inline int xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return pdTRUE; }
inline int xSemaphoreGive(SemaphoreHandle_t) { return pdTRUE; }
// The one task there is, the journal's, runs when the test says so, and once round.
struct TaskWaits {};
inline std::function<void()> fake_task;
inline bool fake_task_woken = false;
inline int xTaskCreate(void (*run)(void *), const char *, int, void *arg, int, TaskHandle_t *) {
  fake_task = [run, arg] { run(arg); };
  return pdTRUE;
}
inline void xTaskNotifyGive(TaskHandle_t) {}
inline uint32_t ulTaskNotifyTake(int, TickType_t) {
  if (!fake_task_woken) throw TaskWaits{};
  fake_task_woken = false;
  return 1;
}
inline void vTaskDelay(TickType_t) {}
inline void run_task_once() {
  fake_task_woken = true;
  try {
    fake_task();
  } catch (const TaskWaits &) {
  }
}

// ---- ESPHome ----
#define VERSION_CODE(a, b, c) (((a) << 16) | ((b) << 8) | (c))
#define ESPHOME_VERSION_CODE VERSION_CODE(2026, 12, 0)

namespace esphome {
inline uint32_t fake_ms = 0, fake_boot_ms = 0;
inline uint32_t millis() { return fake_ms - fake_boot_ms; }
inline uint64_t millis_64() { return millis(); }

template<typename T> T clamp(T v, T lo, T hi) { return std::min(std::max(v, lo), hi); }
inline uint32_t fnv1_hash(const std::string &s) { return std::hash<std::string>{}(s); }
inline bool str_equals_case_insensitive(const std::string &a, const std::string &b) {
  return strcasecmp(a.c_str(), b.c_str()) == 0;
}

struct StringRef {
  std::string s;
  explicit StringRef(const std::string &from) : s(from) {}
  std::string str() const { return s; }
  const char *c_str() const { return s.c_str(); }
  size_t size() const { return s.size(); }
};
using ProgmemStringRef = StringRef;
static constexpr size_t ENTITY_NAME_BUF_SIZE = 128;

/** `written` is what a save leaves in RAM, `flash` what a sync puts beyond a power cut. */
struct FakeFlash {
  std::map<uint32_t, std::vector<uint8_t>> written, flash;
  std::vector<uint32_t> queue;  // as ESPHome's: in the order they were first saved since the last sync
  int power_for{-1};            // that many more values reach flash; -1 = no end to it
  void save(uint32_t key, const uint8_t *p, size_t n) {
    written[key].assign(p, p + n);
    if (std::find(queue.begin(), queue.end(), key) == queue.end()) queue.push_back(key);
  }
  void sync() {
    for (uint32_t key : queue) {
      if (power_for == 0) return;
      if (power_for > 0) power_for--;
      flash[key] = written[key];
    }
    queue.clear();
  }
  void lose_ram() {
    written = flash;
    queue.clear();
    power_for = -1;
  }
};
inline FakeFlash fake_flash;
inline FakeFlash *global_preferences_ptr() { return &fake_flash; }

struct ESPPreferenceObject {
  uint32_t key = 0;
  template<typename T> bool save(const T *value) {
    fake_flash.save(key, reinterpret_cast<const uint8_t *>(value), sizeof(T));
    return true;
  }
  template<typename T> bool load(T *value) {
    auto it = fake_flash.written.find(key);
    if (it == fake_flash.written.end() || it->second.size() != sizeof(T)) return false;
    memcpy(reinterpret_cast<void *>(value), it->second.data(), sizeof(T));
    return true;
  }
};
struct Preferences {
  template<typename T> ESPPreferenceObject make_preference(uint32_t key) { return {key}; }
  bool sync() { fake_flash.sync(); return true; }
};
inline Preferences fake_preferences;
inline Preferences *global_preferences = &fake_preferences;

namespace setup_priority {
static constexpr float HARDWARE = 800, DATA = 600;
}

class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual void on_shutdown() {}
  virtual float get_setup_priority() const { return 0; }
  /** What the scheduler does, after the loop. */
  void run_timers() {
    for (auto &it : intervals_)
      if (millis() - it.last >= it.every) it.last = millis(), it.run();
    auto due = timeouts_;
    for (auto &[name, t] : due)
      if (timeouts_.count(name) && millis() - t.last >= t.every) timeouts_.erase(name), t.run();
  }

 protected:
  struct Timer {
    uint32_t every, last;
    std::function<void()> run;
  };
  void set_interval(const char *, uint32_t ms, std::function<void()> f) { intervals_.push_back({ms, millis(), f}); }
  void set_timeout(const char *name, uint32_t ms, std::function<void()> f) { timeouts_[name] = {ms, millis(), f}; }
  void cancel_timeout(const char *name) { timeouts_.erase(name); }
  std::vector<Timer> intervals_;
  std::map<std::string, Timer> timeouts_;
};

class EntityBase {
 public:
  StringRef get_name_to(char *) const { return name_; }
  template<typename T> ESPPreferenceObject make_entity_preference() { return {next_key_()}; }

 protected:
  static uint32_t next_key_() { return entity_keys++; }
  struct { bool internal; } flags_{};
  StringRef name_{""};
  uint32_t entity_key_ = 0;

 public:
  static inline uint32_t entity_keys = 1;
};

template<typename T> class StateEntity : public EntityBase {
 public:
  void publish_state(const T &value) {
    state = value;
    for (auto &f : callbacks_) f(value);
  }
  void add_on_state_callback(std::function<void(T)> f) { callbacks_.push_back(f); }
  T state{};

 protected:
  std::vector<std::function<void(T)>> callbacks_;
};

namespace sensor {
class Sensor : public StateEntity<float> {
 public:
  Sensor() { state = NAN; }
};
}  // namespace sensor
namespace binary_sensor { class BinarySensor : public StateEntity<bool> {}; }
namespace text_sensor { class TextSensor : public StateEntity<std::string> {}; }
namespace event {
class Event : public EntityBase {
 public:
  void trigger(const std::string &type) { fired.push_back(type); }
  std::vector<std::string> fired;
};
}  // namespace event
namespace button {
class Button : public EntityBase {
 protected:
  virtual void press_action() = 0;
};
}  // namespace button
namespace number {
class Number : public StateEntity<float> {
 public:
  void set(float v) { control(v); }

 protected:
  virtual void control(float value) = 0;
};
}  // namespace number

struct ESPTime {
  time_t timestamp;
  int year, day_of_year;
  bool is_valid() const { return year > 2018; }
};
inline bool fake_clock_set = true;
namespace time {
class RealTimeClock {
 public:
  ESPTime now() {
    if (!fake_clock_set) return {(time_t) (millis() / 1000), 1970, 1};
    return {1798000000 + (time_t) (fake_ms / 1000), 2026, 360};
  }
  void add_on_time_sync_callback(std::function<void()> f) { on_sync = f; }
  std::function<void()> on_sync;
};
}  // namespace time

struct Restart {};
struct Application {
  std::vector<sensor::Sensor *> get_sensors() { return {}; }
  void safe_reboot() { throw Restart{}; }
  const StringRef &get_name() const {
    static const StringRef name("litterbox");
    return name;
  }
  const StringRef &get_friendly_name() const {
    static const StringRef name("Litterbox");
    return name;
  }
};
inline Application App;
}  // namespace esphome
