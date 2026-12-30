#pragma once
// The last 5 seconds of the scale as one reading, for the calibration.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace esphome::litterbox {

class AveragedReading {
 public:
  static constexpr size_t SAMPLES = 50;  // 5 s at 10 a second
  /** Left out at either end, so that a wrong reading or two don't count. */
  static constexpr size_t LEFT_OUT = 2;

  struct Result {
    float mean;    // counts
    float spread;  // standard deviation, counts
    /** At the end of a 24-bit chip's range: the real value is somewhere beyond, and looks perfectly still. */
    bool out_of_range;
  };

  void start() { this->count_ = 0; }

  void add(float counts) {
    if (!std::isfinite(counts)) return;
    this->last_[this->count_++ % SAMPLES] = counts;
  }

  bool ready() const { return this->count_ >= SAMPLES; }

  /** Only once ready(). */
  Result result() const {
    std::array<float, SAMPLES> sorted = this->last_;
    std::sort(sorted.begin(), sorted.end());
    constexpr size_t N = SAMPLES - 2 * LEFT_OUT;
    const float *kept = sorted.data() + LEFT_OUT;
    double sum = 0;
    for (size_t i = 0; i < N; i++) sum += kept[i];
    const double mean = sum / N;
    double squares = 0;
    for (size_t i = 0; i < N; i++) squares += (kept[i] - mean) * (kept[i] - mean);
    // Not >=: four chips added up may go beyond one chip's range.
    const bool out_of_range = kept[0] == -8388608.0f || kept[N - 1] == 8388607.0f;
    return {static_cast<float>(mean), static_cast<float>(std::sqrt(squares / (N - 1))), out_of_range};
  }

 private:
  std::array<float, SAMPLES> last_{};
  size_t count_{0};
};

}  // namespace esphome::litterbox
