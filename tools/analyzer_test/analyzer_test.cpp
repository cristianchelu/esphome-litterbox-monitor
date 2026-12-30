// Single wrong readings in a visit: StateAnalyzer::without_glitch_().
#include "../../components/litterbox/state_analyzer.h"

#include <cmath>
#include <cstdio>
#include <vector>

static constexpr float CAT_KG = 5.0f;
static constexpr float CAT_G = CAT_KG * 1000.0f;
static constexpr float WASTE_G = 30.0f;
/** The shortest squat that counts is 9.2 s, so losing half a second more loses the pee. */
static constexpr int SQUAT = 95;

static int failures = 0;

static void check(bool ok, const char *what, int bad = 0, int of = 0) {
  printf("%s  %s", ok ? "ok  " : "FAIL", what);
  if (!ok && of > 0) printf(" (%d of %d)", bad, of);
  printf("\n");
  if (!ok) failures++;
}

/** One visit at 10 Hz: in, digging, a squat, digging, out. */
struct Visit {
  std::vector<float> g;
  int squat = 0;      // first sample of the squat
  int squat_end = 0;  // one past its last
  int left = 0;       // first sample after the cat has gone
};

/** `sway_g`: how far the squatting cat rocks either side of its weight, once a second. */
static Visit visit(int squat_samples, float sway_g = 1.0f) {
  Visit v;
  auto dig = [&](int n) {
    for (int i = 0; i < n; i++) v.g.push_back(CAT_G + 120.0f * std::sin(i * 2.1f));
  };
  for (int i = 0; i < 20; i++) v.g.push_back(0.0f);
  dig(50);
  v.squat = v.g.size();
  for (int i = 0; i < squat_samples; i++)
    v.g.push_back(CAT_G + sway_g * std::sin(i * 0.628f));
  v.squat_end = v.g.size();
  dig(50);
  v.left = v.g.size();
  for (int i = 0; i < 40; i++) v.g.push_back(WASTE_G);
  return v;
}

static WeightBuffer buf;
static StateAnalyzer analyzer;

static StateResult judge(const std::vector<float> &g) {
  const float cats[SA_MAX_CATS] = {CAT_KG};
  analyzer.init(cats, SA_MAX_CATS);
  buf.reset();
  analyzer.attach_buffer(&buf);
  for (size_t i = 0; i < g.size(); i++) analyzer.process_sample(buf.push(g[i]), i);
  return analyzer.finalize(buf, cats, SA_MAX_CATS);
}

static int still_samples(const StateResult &r) {
  int n = 0;
  for (int i = 0; i < r.period_count; i++)
    if (r.periods[i].state == AnalyzerState::ELIMINATING) n += r.periods[i].end - r.periods[i].start;
  return n;
}

static void a_plain_visit() {
  StateResult r = judge(visit(SQUAT).g);
  check(r.elimination_type == EliminationType::URINATION, "a 9.5 s squat is a pee");
  check(std::abs(r.waste_weight - WASTE_G) < 1.0f, "its waste is what was left behind");
}

/** Not its first or last reading: one neighbour is digging there, so nothing says what it should have been. */
static void a_glitch_in_the_squat(float glitch_g, const char *what) {
  Visit v = visit(SQUAT);
  int lost = 0;
  for (int i = v.squat + 1; i < v.squat_end - 1; i++) {
    std::vector<float> g = v.g;
    g[i] += glitch_g;
    if (judge(g).elimination_type != EliminationType::URINATION) lost++;
  }
  check(lost == 0, what, lost, v.squat_end - v.squat - 2);
}

static void a_glitch_after_the_cat() {
  Visit v = visit(SQUAT);
  int wrong = 0, n = v.g.size();
  for (int i = n - 10; i < n; i++) {
    std::vector<float> g = v.g;
    g[i] -= 2000.0f;
    if (std::abs(judge(g).waste_weight - WASTE_G) > 1.0f) wrong++;
  }
  check(wrong == 0, "one wrong reading in the last second leaves the waste alone", wrong, 10);
}

/** A cat's jolt lasts several readings, and breaks a squat as it always did. */
static void a_jolt_is_not_a_glitch() {
  for (int len = 2; len <= 4; len++) {
    Visit v = visit(100);
    std::vector<float> g = v.g;
    for (int i = 0; i < len; i++) g[v.squat + 50 + i] += 400.0f;
    char what[64];
    snprintf(what, sizeof what, "a jolt of %d readings still breaks the squat", len);
    judge(g);
    // The squat's halves are merged again afterwards, so look at the state on the way.
    const float cats[SA_MAX_CATS] = {CAT_KG};
    analyzer.init(cats, SA_MAX_CATS);
    buf.reset();
    bool broke = false;
    for (int i = 0; i < v.squat_end; i++) {
      analyzer.process_sample(buf.push(g[i]), i);
      if (i > v.squat + 50 && i < v.squat + 65 && analyzer.current_state() == AnalyzerState::OCCUPIED)
        broke = true;
    }
    check(broke, what);
  }
}

/** What a median of three gets wrong: small twitches are the cat, not the scale. */
static void a_restless_cat_stays_restless() {
  Visit v = visit(100);
  for (int i = v.squat; i < v.squat_end; i += 5) v.g[i] += 80.0f;
  check(still_samples(judge(v.g)) == 0, "a cat that twitches isn't made to look still");
}

static void the_record_keeps_the_reading() {
  Visit v = visit(SQUAT);
  const int at = v.squat + 45;
  v.g[at] -= 2000.0f;
  judge(v.g);
  check(std::abs(buf.sample_to_grams(at) - v.g[at]) <= 0.5f, "the visit's record keeps the wrong reading");
}

/**
 * Judging one sample late must not move the squat in the record: its movement
 * is measured there, in 1 s windows, and near the threshold 100 ms decides.
 */
static void the_squat_stays_where_it_was() {
  Visit v = visit(SQUAT);
  StateResult r = judge(v.g);
  int start = -1, end = -1;
  for (int i = 0; i < r.period_count; i++)
    if (r.periods[i].state == AnalyzerState::ELIMINATING) {
      start = r.periods[i].start - v.squat;
      end = r.periods[i].end - v.squat;
    }
  // Where the analyzer put it before it had the filter.
  check(start == 12 && end == 96, "the squat stays where it was in the record");
}

static void nothing_carries_over() {
  Visit v = visit(SQUAT);
  judge(std::vector<float>(20, 9000.0f));
  StateResult after = judge(v.g);
  judge(v.g);
  StateResult again = judge(v.g);
  check(after.period_count == again.period_count && after.periods[0].start == again.periods[0].start,
        "a visit isn't judged by the one before it");
}

int main() {
  a_plain_visit();
  a_glitch_in_the_squat(-2000.0f, "a reading 2 kg too low in the squat doesn't lose the pee");
  a_glitch_in_the_squat(3000.0f, "a reading 3 kg too high in the squat doesn't lose the pee");
  a_glitch_after_the_cat();
  a_jolt_is_not_a_glitch();
  a_restless_cat_stays_restless();
  the_record_keeps_the_reading();
  the_squat_stays_where_it_was();
  nothing_carries_over();
  printf("%s\n", failures ? "FAILED" : "all passed");
  return failures ? 1 : 0;
}
