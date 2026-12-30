# PoopSense

*Zero-AI[1] waste type recognition for smart litterboxes.*

[1] Zero AI at runtime. Plenty of AI was harmed in the making of this
heuristic.

## The Problem

Knowing whether a cat urinated, defecated, or both is genuinely useful
health data -- changes in frequency or ratio can flag UTIs, constipation,
or dietary issues early.

Most smart litterbox manufacturers offer some form of waste classification
these days -- cloud-based classifiers, camera-fed ML models, on-device
neural nets requiring multiple TOPS of compute, some going as far as
loose stool detection and color-changing pH-reactive litter for urinary
health monitoring.  These are serious products with serious hardware
budgets, and none of it is open-source.

PoopSense is not trying to compete with any of that.  It's a parallel,
open-source effort to see how far you can get with nothing but a load
cell, an ESP32, and some arithmetic.

## The Insight

While a cat is settled and actively eliminating, the scale is essentially a
very sensitive motion sensor.  The key observation:

- **Urination** is a low-motion event.  The cat holds still, and the
  scale reading barely moves.  Standard deviation over any one second
  is **low** (typically < 4 g).

- **Defecation** involves periodic muscular effort.  The cat shifts, braces,
  and pushes.  These micro-movements cause the scale reading to wobble.
  Standard deviation is **noticeably higher** (> 4 g).

That's it.  The entire classifier is a single threshold on the short-term
standard deviation of the weight signal during an elimination window.  The rest of
the machinery is just figuring out where that window actually is.

## How It Works

PoopSense rides on top of a state machine that tracks what the cat is doing
on the scale in real time, sample by sample at 10 Hz.

### The State Machine

![The states of a visit and what moves it from one to the next](states.svg)

| State | Meaning |
|---|---|
| **EMPTY** | Nothing on the scale. Waiting for weight to cross the entry threshold. |
| **ENTERING** | Something stepped on, or the cat partially stepped off. Weight is not yet settled. |
| **OCCUPIED** | Weight is present and roughly matches a known cat, but readings are still moving around. The cat is shifting, digging, or getting comfortable. |
| **ELIMINATING** | Weight is stable and close to a known cat value. The cat is sitting still -- likely doing its business. |
| **GAP** | Weight dropped below threshold briefly (repositioning, stepping off). If weight returns, the session resumes; if the gap times out, the session ends. |

The transition from `OCCUPIED` to `ELIMINATING` is gated by a rolling
standard deviation check over a 1-second window (< 16 g -- is the cat holding
reasonably still?), combined with the weight being within 10% of a known cat.
When the cat starts moving again, it drops back to `OCCUPIED`.

A single wrong reading from the HX711 would look like movement for a whole
second.  So a reading over 250 g away from its two neighbours is replaced by
their mean, if those two are within 40 g of each other.  That also removes
some very quick movements of the cat, but not digging or shifting.  It needs
the reading after it, so everything is judged 100 ms late.  The visit record
keeps the readings as they came.

Two representative visits from the same cat show what the state machine
actually sees -- the `ELIMINATING` window lands right where the cat holds
still.  Standard deviation is on a log scale, since digging sits one to two
orders of magnitude above either elimination type.

![Example visit classified as urination, with a median standard deviation of 1.5 g](visit-urination.svg)

![Example visit classified as defecation, with a median standard deviation of 7.3 g](visit-defecation.svg)

A single visit can also have **multiple** `ELIMINATING` periods --
the cat may urinate, shift, then defecate:

![Example visit classified as both: urination at 1.3 g, then defecation at 7.1 g four minutes later](visit-both.svg)

### Post-Processing

When activity ends, the raw state timeline goes through cleanup:

1. **Merge**: Short `OCCUPIED` blips (< 1.5 s) sandwiched between two
   `ELIMINATING` periods get absorbed into one continuous elimination --
   these are just transient body shifts, not real state changes.  Only
   applies if both neighbors last longer than 1 s.
2. **Downgrade**: `ELIMINATING` periods shorter than 8 seconds are demoted to
   `OCCUPIED` -- too brief to be a real elimination event.
3. **Collapse**: Consecutive periods of the same state get merged.

### Motion Metric

Each surviving `ELIMINATING` period is reduced to a single number:

1. **Trim**: The first and last 10 samples (~1 s each) are dropped to avoid
   transition noise from the cat settling in or getting up.
2. **Split**: The rest is cut into 1-second windows (10 samples).
3. **Measure**: The population standard deviation is computed within each
   window.
4. **Median**: The median across all windows is the result.

Earlier versions used one standard deviation over the whole period, where two
or three seconds of movement were enough to misclassify an otherwise still
urination.  The median ignores those, and the short windows keep any slow
drift of the scale itself out of the result.  On the [validation
data](#validation), this reduced misclassified urinations from 64 to 2 out of
840, at the cost of four more misclassified defecations (from 2 to 6 out of
290).

The result is exposed as "Elimination Std Dev".  For visits with more than
one elimination, only the first is reported.

### Classification

| Condition | Result |
|---|---|
| No `ELIMINATING` periods survived | `no_elimination` |
| One period, std dev < 4 g | `urination` |
| One period, std dev >= 4 g | `defecation` |
| Two periods, one below and one above | `both` |
| Anything else | `unknown` |

The 4 g threshold (`SA_URINATION_STD_DEV_THRESHOLD_G`, `"Classification Threshold"`)
is the only tunable for classification, and in practice it separates
the two behaviors cleanly.


## Cat Identification & Weight

Cat identification and cat weight measurement are two different problems.
They use different data, tolerate different amounts of noise, and fail in
different ways -- so they're solved separately.

### Identity

Identity is a majority-vote across the entire visit.  Every sample in
`OCCUPIED` or `ELIMINATING` is matched against configured cat profiles
(same 10% band used elsewhere).  The cat with the most matching samples
wins the attribution; if no profile was ever in range, the visit stays
unattributed.

### Visit Weight

Visit weight only considers stable `ELIMINATING` samples, for the same
reason a kitchen scale has a stability indicator: if the load is still
moving, the number isn't meaningful yet.  Samples where the cat is
shifting, digging, or repositioning stay within the 10% identity band
and count toward the vote, but folding them into a weight average
degrades the figure over time.

Of the qualifying stable periods, the longest continuous stretch is
selected and its mean reported.  This is computed independently of the
identity vote, so the two are cross-checked at the end: a weight more than
10% off the identified cat's stored weight is not saved.

## Validation

The threshold and state machine were developed against ~2 months of
continuous data from a two-cat household, with every event manually tagged
via a webcam pointed at the litterbox.  Not a huge sample, but enough to
tune the heuristics with confidence that no events were missed or
mislabeled.

The current version was later replayed against 29 months of recordings from
the same household.  These are all the visits tagged as either urination or
defecation where exactly one `ELIMINATING` period was found:

![Histogram of elimination standard deviation by tagged waste type](std-dev.svg)

| | Visits | Std dev (middle 95%) | Misclassified |
|---|---|---|---|
| Urination | 840 | 0.9-2.1 g | 2 |
| Defecation | 290 | 4.2-9.2 g | 6 |

Urination clusters tightly, defecation is more spread out, with its lower end
close to the threshold.

Most of the remaining errors come from finding the window, not from the
threshold.  Across all 1955 tagged visits, including `both` and
`no_elimination`, the final classification matched the tag 91% of the time.
The most common failure is a spurious `ELIMINATING` period -- a pause mistaken
for an elimination, or a second period where there was only one.

Some caveats: the data comes from the same cats and scale the heuristics were
tuned on, so other setups will likely do somewhat worse.  Tags were verified
by hand, but mostly pre-filled with the classifier's own guess.  Most visits
were also recorded through Home Assistant at ~7 Hz rather than the native
10 Hz.

## Known Limitations

- **Cats of similar weight** (within ~10%) can't be reliably distinguished.
  This is a fundamental limitation of weight-only identification.

- **Very short eliminations** (< 8 s) are filtered out to avoid false
  positives.  A cat with unusually fast events may occasionally get
  `no_elimination`.

- **Vigilant cats produce false positives.**  A cat that sits motionless
  while scanning for threats looks identical to a cat that's urinating --
  both present as low-motion stillness on the scale.  If your cat tends
  to freeze and surveil mid-visit, expect occasional phantom urination
  events.

- **Diarrhea reads as urination.**  The motion signal depends on the
  physical effort of normal defecation -- the cat braces and shifts, and
  the scale picks that up.  Loose stool passes without any of that, so
  the reading looks identical to urination.  This is worth keeping in
  mind if you're monitoring a cat with GI issues -- the data will
  under-report defecation during flare-ups.

- **The 4 g threshold is empirical.**  It was derived from two cats that
  happened to cluster neatly on either side of it.  Different cats, different
  scale builds, or the same cat at a different age may shift where those
  clusters land.  Different noise floors also play a role.

- **Scale hysteresis hides very small deposits.**  Load cells have a small
  amount of mechanical hysteresis -- a cat can enter, leave nothing, and
  exit, yet the reading shifts by 10-15 g.  Genuinely tiny deposits (e.g. a
  few grams of urine during a UTI bout) fall below that noise floor, so small
  "Waste Weight" values aren't meaningful.  Classification is unaffected, since
  it relies on motion rather than deposited weight.  This is a hardware limitation, not a software one.


## Load Cell Selection

PoopSense only works as well as the underlying weight signal.  If the
load cell plus ADC combination is too coarse, the classifier can't see
the difference it's looking for.

The decision gap is narrow.  On the development build:

- Urination lands around **1-2 g** standard deviation
- Defecation lands around **4-9 g**
- The cutoff sits at **4 g**

That leaves plenty of room on the urination side, but the lowest 5% of
defecations sit within roughly **0.5 g** of the threshold.  If quantization
eats into that margin, near-threshold events become coin flips -- as a rule
of thumb, the scale needs **0.25 g/count or better** to stay comfortably
clear.

Which cell ratings and excitation voltages actually deliver that -- and
how to size the cells for the cat in the first place -- is covered in
the [load cell sizing guide](LOAD_CELLS.md), resolution table included.

## Future Work

**Adaptive threshold calibration.**  The fixed 4 g threshold is a
convenient starting point, but it's really a midpoint between two
clusters -- low-motion (urination) and high-motion (defecation) --
that are specific to each cat and setup.  With a short bootstrapping
period (i.e. a few manually-tagged events of each type), it should be possible
to derive per-cat cluster centers and compute the optimal separator
automatically.  This would also allow the threshold to drift over time as
a cat ages or its habits change, rather than relying on a single static
value that happened to work for the development household.

**Post-elimination digging as confirmation.**  One signal that's visible
in the raw data but not yet exploited: after a real elimination event,
most cats will vigorously cover their waste, producing a distinctive
high-energy burst in the weight signal.  This burst is largely absent
after a non-event (spook, inspection, just passing through).

In theory, detecting a digging phase could serve as a confirmation signal
to reduce false positives from vigilant-cat scenarios.  In practice, the
state machine complexity explodes -- a cat might step out, step back in,
dig, leave, return, dig again -- and modeling all of that purely with
heuristic transitions gets unwieldy fast.  It's a promising direction, but
likely needs a different approach than extending the current state machine.

**Straining detection.**  If PoopSense detects multiple `ELIMINATING`
periods (the cat tried) but no resultant waste above the hysteresis
threshold, that's a potential straining signal worth surfacing.
Correlating this with an audio classifier for vocalization (yowling
during straining is a known distress indicator, and others are already
exploring audio-based detection) could make it more robust, though that's
firmly in sensor-fusion territory.

**Actionable insights.**  Right now PoopSense classifies and reports --
it doesn't act on what it finds.  The interesting part (trending
elimination patterns over time, flagging deviations from a cat's
baseline, alerting when something looks off) lives outside this repo,
in [a separate application](https://github.com/cristianchelu/cat-health) built
to aggregate and surface that data.

In principle, this could happen on-device: an ESP32 has enough headroom
to maintain rolling baselines and fire alerts over MQTT or ESPNow,
and multi-litterbox households could synchronize state between nodes to
get a complete picture per cat.  But that's a substantial layer of
complexity on top of what is currently a sensor firmware, and it hasn't
been built yet.

## Implementation

The entire implementation lives in
[`state_analyzer.h`](../components/litterbox/state_analyzer.h) -- a single C++ header in
the `litterbox` component.  No external dependencies, no network
calls, no cloud.  It runs comfortably within the memory and CPU budget
of a classic ESP32 -- provided the chip has a hardware FPU (see the
README's ESP32 notes); the math is float-heavy and software-float
variants are untested.

---

*A note on naming:* Every smart litterbox brand has a fancy trademarked
name for their waste classifier.  PoopSense is silly; the effort behind
it isn't.
