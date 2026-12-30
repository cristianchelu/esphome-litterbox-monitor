# ESPHome Litterbox Monitor

A DIY smart litterbox: four load cells under the box, an HX711 and an ESP32
running ESPHome. The chip works out everything below from the weight alone,
with no camera, no cloud and no other computer involved, and Home Assistant
gets it as ordinary sensors, buttons and actions.

<p align="center">
  <img src="docs/dashboard.svg" alt="Home Assistant dashboard following three litterbox visits and a scoop, and how the weight signal tells pee from poop"><br>
  <sub>Real data from two real cats, sped up.</sub>
</p>

## Features

- **Knows which cat is which**<br>
  Recognises up to 5 cats by weight, without collars or cameras, and keeps
  track of what each one weighs.

- **Tells pee from poop**<br>
  *PoopSense* looks at how much the cat wobbles while it goes. It also knows
  when a cat did both, or only came to look around.
  [How it works](docs/POOPSENSE.md)

- **Counts every visit**<br>
  Visits, pees and poops per cat, per day, and how long the last visit took.

- **Notices when you scoop**<br>
  Shows how much waste has piled up and how many visits there were since the
  last scoop, and starts over by itself when you clean.
  [How it works](docs/BOX_TRACKING.md)

- **Watches the litter level**<br>
  Shows how much litter is left, in kilograms and as a percentage, and notices
  when you top it up.

- **Reminds you to deep clean**<br>
  Counts down the days to the next full litter change. Put the washed box back
  empty and the countdown restarts.

- **Keeps its own zero**<br>
  Corrects any drift whenever the box comes off the board, and isn't fooled
  when you lift the whole thing to clean underneath.

- **Warns you when the scale is off** *(experimental)*<br>
  Litter stuck under the board or a foot that isn't sitting flat makes the
  readings wander in a way a cat can't.
  [How it works](docs/BOX_TRACKING.md#base-stability)

- **Sets up from Home Assistant**<br>
  Calibrate the scale, set the cats' weights and adjust the settings without
  flashing again.

- **Works on its own**<br>
  Everything is worked out on the ESP32. If you want to dig deeper, it can also
  send the full recording of each visit over MQTT.
  [What it sends](docs/REFERENCE.md#visit-records-over-mqtt)

## Contents

Build it, in this order:

1. [What you need](#what-you-need)
2. [Assembly](#assembly)
3. [Firmware](#firmware)
4. [Calibration](#calibration)

Look things up:

| Document | What's in it |
|---|---|
| [Reference](docs/REFERENCE.md) | Every sensor, setting, button and action, and the MQTT visit records |
| [Choosing load cells](docs/LOAD_CELLS.md) | Sizing formula, worked examples and resolution table |
| [PoopSense](docs/POOPSENSE.md) | How it recognises cats and tells pee from poop, and where it falls short |
| [Box tracking](docs/BOX_TRACKING.md) | How it recognises scoops, top-ups and deep cleans, and what to do when it doesn't |

## What you need

### Load cells

Four strain gauge load cells, one per corner of the baseboard. For a typical
single-cat setup, 6-8 kg each is the sweet spot: strong enough to survive the
cat's landing, small enough that PoopSense can still see grams. For a big cat
or an XL box, work it out with the [sizing guide](docs/LOAD_CELLS.md).

### HX711 amplifier

Any HX711 board works. The most accurate ones have separate `VCC` (5 V for the
load cells) and `VDD` (3.3 V for the ESP32) pins, like the
[SparkFun HX711 v1.1](https://www.sparkfun.com/sparkfun-load-cell-amplifier-hx711.html).

> [!WARNING]
> Some no-name boards have both pins but tie them together. Supplying 5 V to
> one of these _will_ kill the ESP32. Check with a multimeter that `VCC` and
> `VDD` aren't connected before applying power.

### ESP32

A classic ESP32, which the configuration targets, or an ESP32-S3. Both have a
hardware FPU, which PoopSense's math leans on. The S2, C3 and C6 don't, and are
untested.

### Litterbox and base

Any box on a stiff, flat board. For large breeds, the
[IKEA SAMLA 79x57x18 cm/55 l](https://www.ikea.com/us/en/p/samla-box-with-lid-clear-s39440814/#content)
makes a good litterbox, and a
[KOMPLEMENT](https://www.ikea.com/gb/en/p/komplement-shelf-white-90277961/)
shelf a good base.

### For calibration

- A kitchen scale you trust.
- A bathroom scale, to weigh the cats.
- Several water bottles, together about as heavy as the box, the litter and the
  cat (20 kg on the XL build).

## Assembly

Wire the load cells to the HX711 and mount them under the baseboard, following
SparkFun's
[HX711 Hookup Guide](https://learn.sparkfun.com/tutorials/load-cell-amplifier-hx711-breakout-hookup-guide/all).

Then wire the HX711 to the ESP32:

| HX711 pin | ESP32 pin |
|---|---|
| `DOUT` / `DT` | `GPIO16` |
| `SCK` / `CLK` | `GPIO4` |

Other pins work too, as long as you change them in
[`packages/board-esp32.yaml`](packages/board-esp32.yaml).

## Firmware

You need ESPHome 2026.11 or newer.

1. Clone this repo. [`litterbox-monitor.yaml`](litterbox-monitor.yaml) is the
   file you flash. It takes the litterbox itself from [`components/`](components)
   and the rest from [`packages/`](packages), one small file per choice: the
   board, WiFi, Home Assistant and MQTT.

2. Create a `secrets.yaml` next to it:

   ```yaml
   wifi_ssid: "..."
   wifi_password: "..."
   litterbox_api_key: "..."      # 32 random bytes, in base64
   litterbox_ota_password: "..."
   litterbox_ap_password: "..."  # for the fallback hotspot, 8 characters or more
   mqtt_broker: "..."            # host name or IP address, only with MQTT
   ```

   `openssl rand -base64 32` makes a suitable API key. The MQTT broker
   receives [visit records](docs/REFERENCE.md#visit-records-over-mqtt) and
   [readings](docs/MQTT.md), and passes on commands. Home Assistant doesn't
   need it.

3. Edit `litterbox-monitor.yaml`:

   - **`timezone`**, at the top: daily counts start over at midnight there.
   - **`cats`**, at the bottom: your cats' names, up to 5 of them. Each one gets
     its own sensors in Home Assistant. The monitor reads this list once, the
     first time it starts. After that you
     [add and remove cats](docs/REFERENCE.md#add_cat) from Home Assistant.
   - **`board`**, under `packages`: on an ESP32-S3 Super Mini, use
     `board-esp32-s3-supermini.yaml`. For any other board, or another kind of
     scale, copy one of the two and change it. All the litterbox needs is a
     sensor with raw counts, ten times a second.
   - **`mqtt`**, under `packages`: remove the line if you have no broker.
     Otherwise put the username and password it expects in
     [`packages/mqtt.yaml`](packages/mqtt.yaml), instead of
     `litterbox`/`litterbox`.

4. Flash it with ESPHome, **over USB the first time**. Updates can go over WiFi.

   If your monitor runs an older version, do that update over USB too, because
   the flash is [divided differently](docs/REFERENCE.md#flash-layout) now. The
   calibration and the cats' weights are lost, so set those again.

## Calibration

You do this once, from the monitor's device page in Home Assistant. Enable the
`Raw Weight` sensor there first, as it's off by default.

### Scale

1. Weigh the water bottles on the kitchen scale to the nearest gram, in batches
   it can handle, and add them up. Several small bottles beat one big jug:
   [here's why](docs/LOAD_CELLS.md#the-calibration-weight).
2. Enter the total, in grams, as `Calibration Known Weight`.
3. Stand the base on a flat, level surface with **nothing on it**. Use shims if
   you need to.
4. Press `Calibrate Scale`, and leave the base alone for 15 seconds.
5. Put the bottles on the base, press `Calibrate Scale` again, and wait another
   15 seconds. You have 15 minutes to get here from step 4.

`Raw Weight` should now show what the bottles weigh, and about 0 once you take
them off. `Calibration Last Performed` is the current time. If not, the ESPHome log says why, and whether to
repeat only step 5 or start again from step 3.

### Litterbox

1. Put the empty litterbox on the base and enter what `Raw Weight` shows as
   `Empty Box Weight`, in grams. You can skip this, but then deep cleans aren't
   detected and `Litter Remaining` includes the box.
2. Add the litter and press `Reset Clean`.
3. To get `Litter Level` as a percentage, enter what `Litter Remaining` shows
   as `Full Litter Weight`.

### Cats

Weigh yourself on the bathroom scale, then again holding each cat, and
subtract. Within 10% is close enough.

Then give the monitor each weight in kg with the
[`set_cat_weight`](docs/REFERENCE.md#set_cat_weight) action, numbering the cats
in the order you named them, or [`add_cat`](docs/REFERENCE.md#add_cat) for one
that isn't in the YAML. From then on it updates the weights itself.

That's it. The monitor is ready to use.

## Roadmap

- [x] Runtime assisted calibration
- [x] Easier adding/removing of pets
- [x] Distinguish urination/defecation/no-waste events
- [x] Automatic zero calibration whenever the box comes off the board
- [x] Automatic deep clean detection
- [x] Litter top-up detection
- [x] Error state detection (debris stuck underneath, box misaligned), experimental
- [ ] Report a visit as unknown when two cats are too close in weight to tell apart

Trends, alerts for outliers and telling apart cats of similar weight are out of
scope for now\*. They belong in
[Pet Assistant](https://github.com/cristianchelu/cat-health), which has the
history from every device in the house and can work with cameras.

\* Weight alone won't get there, but an ESP32-S3 with a camera, or other sensors
such as gas, may make a single-device approach possible later.

## Acknowledgements

- [Andy Bradford's blog post](https://andybradford.dev/2022/06/02/internet-of-poop-how-and-why-i-built-a-smart-litter-tray/),
  for the initial inspiration
- [markusressel/ESPHome-Smart-Scale](https://github.com/markusressel/ESPHome-Smart-Scale),
  for the auto-tare smart scale code
- [DIY Cat Village](https://www.youtube.com/watch?v=PIszxXKy8H4) on YouTube, for
  the IKEA litterbox hack
- [Purina Petivity](https://www.petivity.com/products/smart-litter-box-monitor),
  for not offering an XL version and propelling this DIY project

## Contributing

Feel free to open an issue or pull request.

## License

[MIT](LICENSE). Use it, change it, build it into your own product.
