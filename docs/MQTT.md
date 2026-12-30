# MQTT topics

**Draft**, open to changes. The firmware does all of it for a box on mains power.
Not built yet: `asleep` and the rest of what a battery box does, and announcing
itself to [Home Assistant](#home-assistant).

It is what a litter box says and takes over MQTT, whatever its board, scale or
power. It is meant for [Pet Assistant](https://github.com/cristianchelu/cat-health),
which reads only `visit/last` today, and for Home Assistant, which finds the
box by itself. Neither needs the other.

Everything sits under the box's own root, `<prefix>/<node>`: `cathealth/litterbox`
unless you change `mqtt_topic`. `<node>` is the ESPHome name of the box, one per
box, and can't be `hub`, which Pet Assistant keeps for itself.

## At a glance

| Topic                 | Way | Kept by the broker | What                                       |
| --------------------- | --- | ------------------ | ------------------------------------------ |
| `status`              | out | yes                | `online`, `asleep` or `offline`            |
| `stats`               | out | yes                | Everything the box knows, cats included    |
| `live`                | out | no                 | The scale right now                        |
| `visit/last`          | out | yes                | The full record of the last visit          |
| `result`              | out | yes                | What came of the last command              |
| `settings/<key>/set`  | in  | yes                | A new value for one setting                |
| `cats/<name>/set`     | in  | yes                | A cat's weight or name, or that it is gone |
| `actions/<key>/run`   | in  | depends            | Something to do once, such as add a cat    |

Two rules hold everywhere:

- **Unknown is `null`, never `0`.** After a power cut the box may not know how
  much waste is in it, and says so.
- **Skip what you don't recognise.** Fields and topics get added. One that is
  here never changes its meaning or its unit.

## What the box says

### `status`

`online` while connected. The broker sets `offline` when the connection is lost.
A battery box says `asleep` before it sleeps, which is normal.
If its battery then dies it stays `asleep`, so go by `at` and `heartbeat_s` in
`stats`.

### `stats`

Sent on connecting, within a few seconds of anything in it changing, and every
`heartbeat_s` in any case.

```json stats
{
  "kind": "litterbox",
  "name": "Litterbox",
  "project": "litterbox",
  "fw": "9c41e07b",
  "power": "mains",
  "at": 1798560000,
  "heartbeat_s": 300,
  "pending": 0,
  "waste_g": 146,
  "visits_since_clean": 3,
  "litter_kg": 4.12,
  "litter_full_kg": 4.6,
  "deep_clean_days": 21,
  "deep_clean_due": 1799500000,
  "box_g": 1690,
  "classification_g": 4.0,
  "scale_kg": 5.956,
  "box_state": "normal",
  "base_unstable": false,
  "zero_drift_g": 12,
  "calibrated_at": 1790000000,
  "rssi": -67,
  "match_tolerance": 0.1,
  "cats": {
    "Luna": { "kg": 4.61, "visits_today": 3, "pees_today": 2, "poops_today": 1 },
    "Țuțu": { "kg": null, "visits_today": 0, "pees_today": 0, "poops_today": 0 }
  },
  "last_visit": { "at": 1798558800, "cat": "Luna", "type": "urination", "duration_s": 74 },
  "last_maintenance": { "at": 1798500000, "type": "scoop" }
}
```

| Field                | Meaning                                                                                     |
| -------------------- | ------------------------------------------------------------------------------------------- |
| `kind`               | Always `litterbox`. Tells it from other devices under the same prefix                        |
| `project`            | The ESPHome name of the box, which its firmware file carries too                             |
| `fw`                 | The running build: the first 8 hex characters of its ELF SHA-256                             |
| `power`              | `mains` or `battery`. A battery box sleeps between visits                                    |
| `at`                 | When this was sent. All times are Unix seconds; `null` while the clock isn't set             |
| `heartbeat_s`        | The longest you should wait for the next one                                                 |
| `pending`            | Visit records not sent yet                                                                   |
| `litter_full_kg`     | A full box of litter. `null`: not set. The level in % is `litter_kg` as a share of it         |
| `box_g`              | The empty box. `null`: not set                                                               |
| `classification_g`   | The wobble that separates a poop from a pee ([PoopSense](POOPSENSE.md))                       |
| `box_state`          | `normal`, `lifted`, `empty` or `off` ([box tracking](BOX_TRACKING.md))                      |
| `match_tolerance`    | How far from a cat's weight a reading still counts as that cat, as a share of it              |
| `cats`               | By name. `kg` is `null` until the cat has been weighed; the box can't recognise it before that |
| `last_visit`         | `cat` is `null` if it matched none. `type` is `urination`, `defecation`, `both`, `no_elimination` or `unknown` |
| `last_maintenance`   | `scoop`, `top_up`, `deep_clean` or `lifted`                                                   |

`last_visit` and `last_maintenance` are `null` until there has been one since
the box started. A box can add fields of its own, such as `battery_v` and
`battery_pct` on a battery box.

### `live`

Once a second at most, and only while the box is awake. It isn't kept, so
nobody mistakes an old reading for the present.

```json live
{
  "kg": 5.956,
  "litter_kg": 4.12,
  "cat_inside": false,
  "box_state": "normal",
  "still": true,
  "calibration": null
}
```

`kg` is everything on the scale. `litter_kg` is the litter by its weight right
now, `null` unless the box is at rest. `still` is whether the scale has settled.
`calibration` is where a [calibration](#calibrating) stands: `taring`, `tared` or
`weighing`, and `null` when none is going on.

### `visit/last`

The binary visit record described in `components/litterbox/visit_blob.h`. It
stays as it is. The box keeps records it couldn't send and sends them oldest
first, so listen all the time: the broker keeps only the newest.

## What the box takes

A sleeping box hears nothing, so a command has to wait for it on the broker, and
the broker keeps one message per topic. That is why:

1. **Each thing you can change has a topic of its own.** Two changes made while
   the box sleeps both arrive. A second change of the same thing replaces the first.
2. **Send commands retained**, except where it says not to.
3. **The box empties the topic when it is done**, whether it did what was
   asked or refused. While the message is there, the command is waiting. This also
   keeps it from being carried out again at the next connection.
4. **Asking for what is already so counts as done.** If the connection drops
   before the topic is emptied, the command comes twice and does no harm.

Payloads are JSON. Changes to the cats, and a scoop, wait until no visit is going on.

### `settings/<key>/set`

The new value, as a bare number. The keys are the fields of `stats`:

| Key                | Range                         |
| ------------------ | ----------------------------- |
| `litter_full_kg`   | 0 to 20, 0 clears it          |
| `deep_clean_days`  | 7 to 30, whole days           |
| `box_g`            | 0 to 10000, 0 clears it       |
| `classification_g` | 1 to 20                       |

### `cats/<name>/set`

`<name>` is the cat's name as `stats` has it, capitals and accents included.

```json cats/Luna/set
{ "kg": 4.72 }
```

```json cats/Luna/set
{ "name": "Lunița" }
```

```json cats/Luna/set
{ "remove": true }
```

A weight is 0 to 20 kg, and 0 clears it. A weight for a cat the box
doesn't know is refused, so that an old message can't bring a cat back.
A new name follows the same rules as in `add_cat`, and the cat keeps its weight
and today's counts. If the box has no cat by the old name but has one by the new,
the rename counts as done. Removing a cat forgets its weight and counts. Visit
records already made keep the name they have.

### `actions/<key>/run`

| Key                | Payload                                | Retained | What it does                               |
| ------------------ | -------------------------------------- | -------- | ------------------------------------------ |
| `add_cat`          | `{"name": "Kitten", "kg": 1.4}`        | yes      | Adds a cat. `kg` can be left out            |
| `scoop`            | `{"at": 1798560000}`                   | yes      | It was scooped then, and the box missed it  |
| `deep_clean`       | `{"at": 1798560000}`                   | yes      | The litter was changed then                 |
| `calibrate_tare`   | `{"at": 1798560000}`                   | **no**   | First step of a [calibration](#calibrating) |
| `calibrate_weight` | `{"at": 1798560000, "kg": 5.0}`        | **no**   | Second step                                 |

- **`add_cat`**: up to 5 cats. One the box already has stays as it is. A name is
  at most 23 bytes, without quotes, backslashes, `/`, `+` or `#`, and can't make
  one of the box's own sensors, as `Raw` would with `Raw Weight`. To add two
  cats to a sleeping box, wait for the topic to be emptied after the first.
- **`scoop`**: refused if a cat has been in since `at`, as zeroing the box then
  would lose that visit's waste.
- **`deep_clean`**: ignored if the box already knows of a later one.
- Both are refused if `at` is more than 30 seconds ahead of the box's clock.

Until its clock is set, the box can't judge `at`, so it leaves a `scoop` or a
`deep_clean` waiting.

### `result`

```json result
{
  "topic": "actions/add_cat/run",
  "payload": { "name": "Kitten", "kg": 1.4 },
  "ok": false,
  "error": "The box knows 5 cats already; remove one first",
  "at": 1798560000
}
```

`error` is `null` when it worked. It is a sentence to show, not a code to match.
`payload` is `null` if the box couldn't read it. This is sent once the change is
saved and the topic emptied; `stats` follows with the new values.

## Calibrating

Someone stands at the scale, so this happens now or not at all. A tare that
waits on the broker could run days later, with the box on the scale. So both
steps carry the time in `at`, and the box refuses one more than 30 seconds old,
or any while its own clock isn't set.

1. Take everything off. Send `calibrate_tare`. `live` says `taring`, then `tared`.
2. Put a known weight on. Send `calibrate_weight` with it. `live` says `weighing`, then `null`.
3. `calibrated_at` in `stats` is new, and `kg` in `live` should now show your
   weight. If not, start over.

Each step takes 5 seconds, and up to 15 if the scale isn't still. If it never is,
`result` says so. `calibration` then goes back to `null`, or to `tared` if only
the second step has to be repeated. It also goes back to `null` when no known
weight comes for 15 minutes.

## Home Assistant

**Not built yet.** The box announces itself to Home Assistant's MQTT integration, so there is
nothing to set up per box. There is one retained message for the box,
`homeassistant/device/<node>/config`, and one for each cat,
`homeassistant/device/<node>_cat_<id>/config`, where `<id>` is the FNV-1a hash of
the name in hex. Adding a cat sends its message, removing one empties it.

That message and `stats` can cross on the way, so the template of a cat's entity
has to cope with `stats` that don't have the cat: `{{ value_json.cats.get("Luna", {}).get("kg") }}`.

The cats' entities are on the box's own device. Entities have the names they have
in the build that uses the ESPHome API: `Waste Weight`, `Luna Daily Visits`. On a
battery box the readings turn unavailable after two missed heartbeats.

What a person can do there:

- type a name into **Add Cat**, and the cat's entities appear;
- type its weight into **Luna Set Weight**, or press **Luna Remove**;
- change the settings, and press **Reset Clean** or **Reset Deep Clean Timer**;
- read in **Last Command** why something was refused.

Pet Assistant can announce the same box to Home Assistant with its own entities.
If you use that, set `discovery: false` under `litterbox_mqtt:` or you will have
the box twice.

## Safety

Anyone who can publish to your broker can do all of the above. Use a
password on the broker.
