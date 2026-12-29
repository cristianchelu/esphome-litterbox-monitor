// The Home Assistant cards in docs/dashboard.svg. Graphs and the gauge can't be captured, so draw.py draws them from data.json.
// Run by homeassistant.readme-animation in https://github.com/cristianchelu/oddware, last with 904b875
import fs from "node:fs";

const data = JSON.parse(fs.readFileSync(new URL("./data.json", import.meta.url)));
const NOW = "2026-12-29T18:00:00+02:00";

const HALF = 188, COLUMN = 384;
const weight = { unit_of_measurement: "kg", icon: "mdi:scale-bathroom", device_class: "weight", state_class: "measurement" };

/** entity: [state, attributes] */
const STATES = {
  "sensor.jazz_weight": ["6.36", weight],
  "sensor.luna_weight": ["4.71", weight],
  "sensor.waste_weight": ["54", { icon: "mdi:emoticon-poop", unit_of_measurement: "g" }],
  "sensor.visits": ["1", { icon: "mdi:eye", state_class: "measurement" }],
  "sensor.deep_clean_timer": ["25", { icon: "mdi:broom", unit_of_measurement: "d", device_class: "duration" }],
  "button.reset_clean": ["2026-12-28T10:36:17+00:00", { icon: "mdi:broom" }],
  "sensor.calibration": ["2026-09-28T11:16:16+00:00", { device_class: "timestamp" }],
  "binary_sensor.activity_off": ["off", { device_class: "motion" }],
  "binary_sensor.activity_on": ["on", { device_class: "motion" }],
};
const daily = (cat) => ["Visits", "Pee", "Poops"].map((kind) => `sensor.${cat.toLowerCase()}_daily_${kind.toLowerCase()}`);
for (const cat of ["Jazz", "Luna"])
  for (const [i, kind] of ["Visits", "Pee", "Poops"].entries())
    STATES[daily(cat)[i]] = ["1", { friendly_name: kind, state_class: "measurement" }];

const tile = (entity, name, options) => ({ type: "tile", entity, name, ...options });
const press = { icon_tap_action: { action: "perform-action", perform_action: "button.press" }, color: "teal" };
const badge = (entity, icon) => ({ type: "entity", show_state: true, show_icon: true, entity, icon });
const litterbox = (activity) => ({
  type: "heading",
  heading: "Litterbox",
  icon: "mdi:emoticon-poop",
  badges: [badge("sensor.calibration", "mdi:scale-unbalanced"), badge(`binary_sensor.activity_${activity}`, "mdi:cat")],
});
const bars = { type: "statistics-graph", chart_type: "bar", stat_types: ["max"], period: "day" };

const heading = (heading) => ({ type: "heading", heading, icon: "mdi:cat", tap_action: { action: "navigate", navigation_path: "/lovelace" } });
const weigh = (cat) => ({ type: "sensor", graph: "line", entity: `sensor.${cat}_weight`, name: "Weight" });
const visits = ["Luna", "Jazz"].map((cat) => ({ entity: daily(cat)[0], name: `${cat} visits` }));

/** name: [card, width, height] */
const CARDS = {
  "jazz-heading": [heading("Jazz"), COLUMN],
  "luna-heading": [heading("Luna"), COLUMN],
  jazz: [weigh("jazz"), COLUMN, 120],
  luna: [weigh("luna"), COLUMN, 120],
  daily: [{ ...bars, entities: daily("Jazz"), days_to_show: 4 }, COLUMN, 248],
  "litterbox-off": [litterbox("off"), COLUMN],
  "litterbox-on": [litterbox("on"), COLUMN],
  waste: [tile("sensor.waste_weight", "Waste weight"), HALF, 56],
  visits: [tile("sensor.visits", "Visits since scoop"), HALF, 56],
  replace: [tile("sensor.deep_clean_timer", "Replace litter", press), HALF, 56],
  scoop: [tile("button.reset_clean", "Scoop", press), HALF, 56],
  chart: [{ ...bars, entities: visits }, COLUMN, 376],
};

export default async function capture({ openStudio, SCHEMES }) {
  const captureScheme = async (scheme) => {
    const page = await openStudio({ scheme, now: NOW });
    const cards = await page.evaluate(
      async ([states, cards]) => {
        const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
        for (const [entity, [state, attributes]] of Object.entries(states)) await studio.setState(entity, state, attributes);

        let y = 0;
        const mount = async (wanted) => {
          for (const [name, [card, width, height]] of Object.entries(cards)) {
            if ((card.type === "statistics-graph") !== wanted) continue;
            await studio.mount(name, card, { y, width, height });
            y += (height ?? 40) + 8;
          }
        };
        await mount(false);
        const others = studio.captureCards();

        // The demo records nothing, and without statistics a graph has no legend.
        const home = document.querySelector("home-assistant"), { config, callWS } = home.hass;
        const answers = {
          "recorder/get_statistics_metadata": ({ statistic_ids }) =>
            statistic_ids.map((statistic_id) => ({ statistic_id, mean_type: 1, has_mean: true, has_sum: false, name: null, source: "recorder" })),
          "recorder/statistics_during_period": ({ statistic_ids }) => {
            const start = new Date(2026, 11, 29).getTime();
            return Object.fromEntries(statistic_ids.map((id) => [id, [{ start, end: start + 86400000, max: 1 }]]));
          },
        };
        home._updateHass({
          config: { ...config, components: [...config.components, "recorder", "history"] },
          callWS: async (message) => answers[message.type]?.(message) ?? callWS(message),
        });
        await sleep(300);

        await mount(true);
        await sleep(2000);
        return { ...studio.captureCards(), ...others };
      },
      [STATES, CARDS]
    );
    await page.close();
    return [scheme, cards];
  };
  return { captures: Object.fromEntries(await Promise.all(SCHEMES.map(captureScheme))), data };
}
