#pragma once
#include <algorithm>
#include <cmath>

#include "state_analyzer.h"

/**
 * Can the scale be trusted? See docs/BOX_TRACKING.md, "Base stability".
 *
 * A cat fully in the box weighs the same wherever it stands, so the average
 * reading should hold still however hard it digs. When it doesn't, the
 * cells aren't adding up to the real weight: debris under the board, a base
 * twisting on an uneven floor, a cell unlike the others.
 */

/** Below this nothing cat-sized was on the scale. */
static const float WB_MIN_LOAD_G = 1500.0f;
/** A sample this far from the rest of its second is a garbled reading... */
static const float WB_GLITCH_G = 1500.0f;
/** ...if there are no more than this many of them. */
static const int WB_GLITCH_MAX = 2;
/** Share of the visit's usual load that counts as still fully in. */
static const float WB_ON_FRAC = 0.88f;
/** Seconds dropped at each end of that stretch: stepping in, stepping out. */
static const int WB_TRIM_S = 2;
/** Shortest stretch worth a score, after trimming. */
static const int WB_MIN_S = 20;
/** Averaging window; long enough that digging cancels out. */
static const int WB_WINDOW_S = 10;

struct VisitWobble {
  float wobble_g;  // how far the average wandered; NAN if there was no score
  float load_g;    // what was on the scale for most of the visit
};

/** Mean of one second of samples, garbled ones left out. */
inline float wb_second(const WeightBuffer &buf, int second) {
  float s[SA_MOTION_HZ];
  float sorted[SA_MOTION_HZ];
  for (int i = 0; i < SA_MOTION_HZ; i++)
    sorted[i] = s[i] = buf.sample_to_grams(second * SA_MOTION_HZ + i);
  std::sort(sorted, sorted + SA_MOTION_HZ);
  const float mid = sorted[SA_MOTION_HZ / 2];
  float sum = 0.0f, kept_sum = 0.0f;
  int kept = 0;
  for (float x : s) {
    sum += x;
    if (std::fabs(x - mid) > WB_GLITCH_G) continue;
    kept_sum += x;
    kept++;
  }
  return SA_MOTION_HZ - kept <= WB_GLITCH_MAX ? kept_sum / kept : sum / SA_MOTION_HZ;
}

/** Quantile of an ascending array, interpolated between neighbours. */
inline float wb_quantile(const float *sorted, int n, float q) {
  const float at = q * (n - 1);
  const int i = static_cast<int>(at);
  if (i + 1 >= n) return sorted[n - 1];
  return sorted[i] + (at - i) * (sorted[i + 1] - sorted[i]);
}

/**
 * Score a finished visit: the spread (3rd to 97th percentile) of the 10 s
 * average over the longest stretch with the cat fully in.
 *
 * Borrows the analyzer's scratch, so it runs after finalize(), never during.
 * The scratch holds one value per second, which is why the seconds are read
 * twice: once to sort for the usual load, once in order.
 */
inline VisitWobble score_wobble(const WeightBuffer &buf) {
  VisitWobble out = {NAN, 0.0f};
  const int n = std::min(buf.count() / SA_MOTION_HZ, SA_MAX_MOTION_WINDOWS);
  if (n < WB_MIN_S) return out;
  float *v = sa_motion_rms_scratch();

  for (int i = 0; i < n; i++) v[i] = wb_second(buf, i);
  std::sort(v, v + n);
  const float top = wb_quantile(v, n, 0.9f);
  if (top < WB_MIN_LOAD_G) return out;
  const float *loaded = std::upper_bound(v, v + n, 0.6f * top);
  out.load_g = wb_quantile(loaded, static_cast<int>(v + n - loaded), 0.5f);

  for (int i = 0; i < n; i++) v[i] = wb_second(buf, i);
  int best_start = 0, best_len = 0, start = 0;
  for (int i = 0; i < n; i++) {
    const float a = v[std::max(i - 1, 0)], b = v[i], c = v[std::min(i + 1, n - 1)];
    const float mid = std::max(std::min(a, b), std::min(std::max(a, b), c));
    if (mid <= WB_ON_FRAC * out.load_g) {
      start = i + 1;
    } else if (i + 1 - start > best_len) {
      best_start = start;
      best_len = i + 1 - start;
    }
  }
  const int len = best_len - 2 * WB_TRIM_S;
  if (len < WB_MIN_S) return out;

  // In place: the average written at i only needs seconds from i on.
  const float *x = v + best_start + WB_TRIM_S;
  const int averages = len - WB_WINDOW_S + 1;
  for (int i = 0; i < averages; i++) {
    float sum = 0.0f;
    for (int k = 0; k < WB_WINDOW_S; k++) sum += x[i + k];
    v[i] = sum / WB_WINDOW_S;
  }
  std::sort(v, v + averages);
  out.wobble_g = wb_quantile(v, averages, 0.97f) - wb_quantile(v, averages, 0.03f);
  return out;
}

/**
 * The cat was all the way in: it went, left something, or weighed what the
 * heaviest cat does. Anything less could be a heavier cat half in the box.
 */
inline bool wobble_cat_surely_in(const StateResult &visit, float load_g, float heaviest_cat_g) {
  switch (visit.elimination_type) {
    case EliminationType::URINATION:
    case EliminationType::DEFECATION:
    case EliminationType::BOTH:
      return true;
    case EliminationType::NO_ELIMINATION:
    case EliminationType::UNKNOWN:
      break;
  }
  if (visit.waste_weight >= 15.0f && visit.waste_weight <= 250.0f) return true;
  return heaviest_cat_g > 0.0f && load_g > 0.9f * heaviest_cat_g;
}

/**
 * Doubt about the scale, from 0 to FULL, carried from visit to visit.
 *
 * Two wobbly visits fill it. One that may have been a cat half in the box
 * wobbles with nothing wrong, so it counts for a quarter of that. A clean
 * visit drains a little. Once full it stays full until CLEAN_TO_CLEAR clean
 * visits in a row, so a lucky one doesn't call off a real problem.
 */
struct WobbleMeter {
  static constexpr int FULL = 8;
  static constexpr int SURE = 4;
  static constexpr int UNSURE = 1;
  static constexpr int CLEAN_TO_CLEAR = 2;

  int level;
  int clean_run;

  bool full() const { return level >= FULL; }

  void add(bool wobbly, bool surely_in) {
    if (wobbly) {
      clean_run = 0;
      level = std::min(FULL, level + (surely_in ? SURE : UNSURE));
      return;
    }
    clean_run = std::min(clean_run + 1, CLEAN_TO_CLEAR);
    if (full()) {
      if (clean_run >= CLEAN_TO_CLEAR) level = 0;
    } else {
      level = std::max(0, level - 1);
    }
  }
};
