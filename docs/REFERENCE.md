# Reference

Everything the monitor adds to Home Assistant, and what it sends over MQTT.
To build and set one up, start with the [README](../README.md).

- [Cats](#cats)
- [Litterbox](#litterbox)
- [Settings](#settings)
- [Buttons](#buttons)
- [Actions](#actions)
- [Diagnostics](#diagnostics)
- [Letting it sleep](#letting-it-sleep)
- [Visit records over MQTT](#visit-records-over-mqtt)
- [More than one litterbox](#more-than-one-litterbox)

Entities marked *off by default* exist but are disabled. Enable them from the
device's page in Home Assistant.

## Cats

One set per cat, named after it. [`add_cat`](#add_cat),
[`remove_cat`](#remove_cat) and [`rename_cat`](#rename_cat) change them. Daily
counts start over at midnight in the configured timezone.

| Entity | Unit | What it tells you |
|---|---|---|
| **Weight** | kg | The cat's stored weight, updated when it is recognised on a visit. Unknown until you set it with [`set_cat_weight`](#set_cat_weight). |
| **Daily Visits** | | Visits today. |
| **Daily Pee** | | Urinations today. |
| **Daily Poops** | | Defecations today. |

## Litterbox

| Entity | Unit | What it tells you |
|---|---|---|
| **Activity** | | On while something is happening in or around the box. |
| **Elimination Type** | | Result of the last event: `urination`, `defecation`, `both`, `no_elimination` or `unknown`. See [PoopSense](POOPSENSE.md). |
| **Event Duration** | s | How long the last event took. |
| **Visits since clean** | | Cat visits since the last scoop or deep clean. |
| **Waste Weight** | g | Estimated waste in the box since the last scoop or deep clean. |
| **Litter Remaining** | kg | Estimated litter left in the box. |
| **Litter Level** | % | Litter Remaining as a share of Full Litter Weight. Unavailable until you set that. |
| **Litter Added** | g | Litter poured in at the last top-up or deep clean. *Off by default.* |
| **Deep Clean Timer** | days | Days left until the next deep clean. |
| **Deep Clean Due** | | The same deadline as a date and time. |
| **Maintenance** | | Event that fires `scoop`, `top_up`, `deep_clean` or `lifted` once the counters are updated. Made for automations. See [Box Tracking](BOX_TRACKING.md). |
| **Base Stability** | | *Experimental.* Reports a problem when recent visits wobbled in a way a cat can't cause, such as with debris under the board. Visits are still recorded as usual. See [Base stability](BOX_TRACKING.md#base-stability). |
| **Calibration Last Performed** | | When the scale was last calibrated. |

Visits since clean, Waste Weight and Litter Remaining survive an update, a crash
or sleep, unless the box is then more than `min_clean_event_weight` (20 g)
lighter: it may have been scooped unseen. After a power cut, or a restart or
sleep (not a crash) with the box off the board, they come back only if it still
weighs the same, to within that much. Otherwise they stay unknown until it is cleaned or
you press **Reset Clean**.

## Settings

All of these are kept across reboots.

| Entity | Range | Default | What it does |
|---|---|---|---|
| **Litter Change Interval** | 7-30 days | 30 | Time between deep clean reminders. |
| **Calibration Known Weight** | 1000-40000 g | 1000 | Total of the weights you calibrate with. |
| **Empty Box Weight** | 0-10000 g | 0 | Subtracted to get Litter Remaining, and used to recognise a deep clean. At 0, deep cleans are not detected. |
| **Full Litter Weight** | 0-20 kg | 0 | How much litter a freshly filled box holds, which Litter Level counts as 100%. At 0, Litter Level stays unavailable. |
| **Classification Threshold** | 1-20 g | 4 | Standard deviation above which an elimination counts as a poop. Raise it if pees get reported as poops, lower it if poops get reported as pees. |

The limits used to recognise scoops, top-ups and lifts are options of
`litterbox:` in the YAML. [Box Tracking](BOX_TRACKING.md) lists them and
explains how they are used.

## Buttons

| Button | What it does |
|---|---|
| **Calibrate Scale** | The first press zeroes the bare board. The second, with the known weight on it, finishes the [calibration](../README.md#calibration). |
| **Reset Clean** | Zeroes the scale, the waste weight and the visits, and measures the litter again. You need it once after setup, and later only if a scoop wasn't detected. |
| **Reset Deep Clean Timer** | Restarts the deep clean countdown. |

## Actions

### `add_cat`

Adds a cat, up to 5 of them. Its sensors appear by themselves.

| Parameter | Type | |
|---|---|---|
| `name` | string | Up to 23 bytes, without quotes, `\`, `/`, `+` or `#` |
| `weight` | float | kg, 0-20. 0 if you don't know it yet. |

The monitor can't recognise a cat until it has a weight. It restarts to show
the change, once no visit is going on. The waste weight and the visits survive
that restart.

### `remove_cat`

Removes the cat called `name`, with its weight and today's counts. It restarts
like `add_cat`.

### `rename_cat`

Gives the cat called `name` a new one, `new_name`. It keeps its weight and
today's counts, and restarts like `add_cat`.

To Home Assistant the sensors are new, so their history stays under the old
name. Visit records already made keep it too.

### `set_cat_weight`

Sets a cat's stored weight, which is how the monitor recognises it.

| Parameter | Type | |
|---|---|---|
| `cat` | int | Its `id` in [`get_cats`](#get_cats). For cats from the YAML, their place in the list. |
| `weight` | float | kg, 0-20. 0 clears it. |

For example, `cat: 1` and `weight: 5.2` set the first cat to 5.2 kg. Values out
of range are answered with an error.

### `get_cats`

Lists the cats, with the number `set_cat_weight` takes for each and
the weight stored for it:

```json
{"match_tolerance": 0.1, "cats": [{"id": 1, "name": "Cat 1", "weight": 5.2}]}
```

Weights are in kg, 0 when none is stored. A reading counts as a cat when it is
within `match_tolerance` of its weight, so 0.1 means 10%.

### `calibration_tare` and `calibration_weight`

The two presses of Calibrate Scale as separate actions. Call
`calibration_tare` with the board bare, then `calibration_weight` with the
weights on it and their total as `known_weight_kg` (float, in kg, unlike the
Calibration Known Weight setting). Problems are reported in the ESPHome log.

Each step averages 5 seconds of readings, leaving out the two highest and the two
lowest, and gives up after 15 seconds if they are never steady enough:

| Step | Refused when | Then |
|---|---|---|
| Either | Too few readings came, they are all exactly the same, or the scale is at the end of its range | Repeat this step |
| Bare board | The readings spread by over 250 counts (`calibration_noise`) | Start again |
| Known weight | They spread by over 5 g (a quarter of `vibration_threshold`), as they also seem to when the weight isn't on | Repeat this step |
| Known weight | The bare board's readings turn out to have spread by over 5 g | Start again |

If the first step was lost, the press meant for the weight becomes the first step.
Pressed again on the bare board, a scale that was calibrated before sees that and
takes it for the first step. A new one can't, so check that `Raw Weight` is about
0 on the bare board.

The spread is a standard deviation. The first step has to go by counts, as the
box doesn't know yet how many make a gram. The bare board's reading is kept for
15 minutes after the last attempt. The old calibration stays until a new one is
finished.

## Diagnostics

For tuning, and for finding out why something was or wasn't detected.

| Entity | Unit | What it tells you |
|---|---|---|
| **State Machine** | | What the analyzer sees right now: `empty`, `entering`, `occupied`, `eliminating` or `gap`. |
| **Box State** | | `normal`, `lifted` (monitor in the air), `off` (bare board) or `empty` (washed box back, no litter yet). |
| **Elimination Std Dev** | g | Median 1-second standard deviation of the weight during the last elimination, or the first one if that visit had several. Compare it with the Classification Threshold. |
| **Scale Wobble** | g | How far the average weight wandered during the last visit. Under 100 is normal. |
| **Tared Weight** | kg | Weight on the scale since the last event ended, so 0 when nobody is in the box. |
| **WiFi Signal** | dBm | Signal strength, once a minute. |
| **Raw Weight** | kg | Everything on the board, box and litter included. You need it for [calibration](../README.md#calibration). *Off by default.* |
| **Unfiltered Weight** | kg | Every single reading, 10 a second, only during an event. *Off by default.* |
| **Analog sensor value** | | The HX711's count, before calibration. *Off by default.* |
| **Measured Box Weight** | g | What the empty box weighed after the last deep clean, to compare with Empty Box Weight. *Off by default.* |
| **Zero Drift** | g | What the bare board read the last time the box was off, before the zero was corrected. *Off by default.* |
| **Occupancy** | | On while there is weight in the box. *Off by default.* |
| **Vibration** | | On while the reading is moving. *Off by default.* |
| **Cat Event** | | On when the weight has been close to a known cat's for 2 seconds. *Off by default.* |

## Letting it sleep

For a box on a battery, or anything else that has to know when the box can be
left alone. Call these from a lambda, with the `id` of `litterbox:`.

| Function | What it tells you |
|---|---|
| `id(box).is_busy()` | A visit or cleaning is going on, a calibration is under way, a change of cats is waiting, or a visit hasn't been sent |
| `id(box).in_use()` | The same without the unsent visits. They are safe in flash and can wait for the next time |
| `id(box).unsent_visits()` | How many of those there are |
| `id(box).last_visit()` | When the last visit ended (Unix time), 0 if unknown. Kept across restarts. One by a cat it doesn't recognise counts only if something was left |
| `id(box).cat_in_since(at)` | Whether a cat has been in since then, or may have been. After a restart, sleep or a power cut it is yes if the box weighs more than 20 g more or less, or something of 0.9 kg or more was in as it started. A kitten under that can be missed |
| `id(box).calibration()` | `zero_counts`, `counts_per_kg`, `at` (Unix time, 0 if unknown) and `valid()` |

Before you pass on a scoop that is reported late, wait until the clock is set
and `in_use()` is false, then ask `cat_in_since()`. If it says yes,
`reset_clean()` would lose that visit's waste.

`is_busy()` and `in_use()` have no time limit, so set one of your own.
`is_busy()` stays true while the broker is away. Both can stay true with
something heavy left in the box that the scale never reads quite still, and do
for 15 minutes after a calibration left at its first step.

Both turn false a few seconds after the box is taken off the board, such as to
wash it. If it then sleeps through the box coming back, that isn't recorded as a
deep clean: waste and visits turn unknown until it is cleaned
or you press **Reset Clean**, unless it weighs the same as before.

## Visit records over MQTT

Home Assistant talks to the monitor over ESPHome's native API and doesn't need
MQTT. The broker receives a record of each visit: every sample the
analyzer saw, plus what it concluded, so that the visit can be replayed and
studied elsewhere.

| Topic | Content |
|---|---|
| `cathealth/litterbox/visit/last` | The last visit, retained, in the binary format described in [`visit_blob.h`](../components/litterbox/visit_blob.h) |
| `cathealth/litterbox/status` | `online` or `offline`, retained |

Change the `mqtt_topic` substitution to publish somewhere else, which you'll
need with more than one monitor on the same broker.

Records are written to flash before they are sent. If the broker is down they
wait there and go out when it comes back. There is
[room for over a hundred](#flash-layout).

[MQTT topics](MQTT.md) describes the rest: readings, settings and cats over
MQTT. Anyone who can publish to your broker can change those, so give it a
password.

## Flash layout

| | 4 MB board | 8 MB or more |
|---|---|---|
| Firmware, two copies | 1536 KB each | 3072 KB each |
| Settings | 64 KB | 64 KB |
| Visits | 896 KB, about 130 typical ones | 1920 KB, about 290 |

The firmware picks one by the `flash_size` in your board's file under
`packages/`.

The analyzer needs the visits partition too, with or without MQTT. Only the
last seven minutes of a visit fit in RAM and the rest is read back from flash,
so without it a longer visit is counted but not classified.

Normal updates over WiFi don't change the layout. A 4 MB monitor with the
earlier 512 KB visits partition works as it is, with room for fewer visits.

To give a monitor the new layout, flash it over USB. It can also go over WiFi,
but if that fails halfway the monitor may not start until you flash it over USB:

1. Install the new firmware over WiFi, as usual.
2. Run `esphome upload litterbox-monitor.yaml --partition-table`.

Either way, calibrate again and set the box weight, the litter weight and the
cats' weights. Some of the old settings may survive, so don't trust one because
it looks right.

To use a layout of your own, copy one of the
[two tables](../components/litterbox/) next to your YAML and name it under
`esp32`, as `partitions: my-table.csv`. Keep the name `visits`.

## More than one litterbox

Each monitor keeps its own copy of the cats' weights. To keep them in step,
add a Home Assistant automation that calls `set_cat_weight` on the other boxes
whenever a cat's Weight changes on one.
