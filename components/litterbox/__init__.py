"""The litter box itself: visits, cats, litter and calibration, from any scale.

Knows nothing about chips, ADCs, Home Assistant or MQTT. It takes a sensor
that gives raw counts ten times a second and a clock, and makes the entities.
"""

import logging
from pathlib import Path

from esphome import core
import esphome.codegen as cg
from esphome.components import (
    binary_sensor,
    button,
    event,
    number,
    sensor,
    text_sensor,
    time as time_,
)
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    CONF_NAME,
    CONF_TIME_ID,
    CONF_UPDATE_INTERVAL,
    DEVICE_CLASS_DURATION,
    DEVICE_CLASS_MOTION,
    DEVICE_CLASS_OCCUPANCY,
    DEVICE_CLASS_PROBLEM,
    DEVICE_CLASS_TIMESTAMP,
    DEVICE_CLASS_VIBRATION,
    DEVICE_CLASS_WEIGHT,
    ENTITY_CATEGORY_CONFIG,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
)
import esphome.final_validate as fv

_LOGGER = logging.getLogger(__name__)

CODEOWNERS = ["@cristianchelu"]
AUTO_LOAD = ["binary_sensor", "button", "event", "number", "sensor", "text_sensor"]

CONF_SCALE = "scale"
CONF_CATS = "cats"
MAX_CATS = 5
PARTITION_TABLES = (4, 8)  # MB of flash

litterbox_ns = cg.esphome_ns.namespace("litterbox")
CatSensor = litterbox_ns.class_("CatSensor", sensor.Sensor)
Litterbox = litterbox_ns.class_("Litterbox", cg.Component)
Setting = litterbox_ns.class_("Setting", number.Number, cg.Component)
ActionButton = litterbox_ns.class_("ActionButton", button.Button)
ButtonAction = litterbox_ns.enum("ButtonAction", is_class=True)

DIAG = {"entity_category": ENTITY_CATEGORY_DIAGNOSTIC}
CONFIG = {"entity_category": ENTITY_CATEGORY_CONFIG}
MEASURED = {"state_class": STATE_CLASS_MEASUREMENT}
OFF = {"disabled_by_default": True}


def _sensor(unit=None, decimals=0, icon=None, **kw):
    if unit:
        kw["unit_of_measurement"] = unit
    if icon:
        kw["icon"] = icon
    return sensor.sensor_schema(accuracy_decimals=decimals, **kw)


# Every entity: name, schema, defaults besides the name. The names are what
# Home Assistant and Pet Assistant know them by, so they are part of the
# contract; a config can still rename or hide any of them.
# fmt: off
SENSORS = {
    "waste_weight": ("Waste Weight", _sensor("g", 0, "mdi:emoticon-poop"), {}),
    "visits_since_clean": ("Visits since clean", _sensor(None, 0, **MEASURED), {}),
    "litter_remaining": ("Litter Remaining", _sensor("kg", 2, "mdi:tray-full"), {}),
    "litter_level": ("Litter Level", _sensor("%", 0, "mdi:tray-full", **MEASURED), {}),
    "litter_added": ("Litter Added", _sensor("g", 0, "mdi:tray-arrow-down", **MEASURED), OFF),
    "deep_clean_timer": ("Deep Clean Timer", _sensor("d", 1, "mdi:broom", device_class=DEVICE_CLASS_DURATION, **MEASURED), {}),
    "deep_clean_due": ("Deep Clean Due", _sensor(None, 0, "mdi:broom", device_class=DEVICE_CLASS_TIMESTAMP), {}),
    "event_duration": ("Event Duration", _sensor("s", 0, "mdi:timer-outline", device_class=DEVICE_CLASS_DURATION, **MEASURED), {}),
    "elimination_std_dev": ("Elimination Std Dev", _sensor("g", 1, "mdi:chart-bell-curve", **MEASURED, **DIAG), {}),
    "scale_wobble": ("Scale Wobble", _sensor("g", 0, "mdi:scale-unbalanced", **MEASURED, **DIAG), {}),
    "measured_box_weight": ("Measured Box Weight", _sensor("g", 0, "mdi:scale", **MEASURED, **DIAG), OFF),
    "zero_drift": ("Zero Drift", _sensor("g", 0, "mdi:scale-off", **MEASURED, **DIAG), OFF),
    "tared_weight": ("Tared Weight", _sensor("kg", 3, "mdi:scale", **DIAG), {}),
    "raw_weight": ("Raw Weight", _sensor("kg", 3, "mdi:scale-unbalanced", device_class=DEVICE_CLASS_WEIGHT, **MEASURED, **DIAG), OFF),
    "unfiltered_weight": ("Unfiltered Weight", _sensor("kg", 3, "mdi:scale-unbalanced", device_class=DEVICE_CLASS_WEIGHT, **MEASURED, **DIAG), OFF),
    "calibration_last_performed": ("Calibration Last Performed", _sensor(None, 0, "mdi:calendar-clock", device_class=DEVICE_CLASS_TIMESTAMP), {}),
}
TEXT_SENSORS = {
    "elimination_type": ("Elimination Type", text_sensor.text_sensor_schema(icon="mdi:toilet"), {}),
    "state_machine": ("State Machine", text_sensor.text_sensor_schema(icon="mdi:state-machine", **DIAG), {}),
    "box_state": ("Box State", text_sensor.text_sensor_schema(icon="mdi:tray", **DIAG), {}),
}
BINARY_SENSORS = {
    "activity": ("Activity", binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_MOTION), {}),
    "occupancy": ("Occupancy", binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_OCCUPANCY, **DIAG), OFF),
    "vibration": ("Vibration", binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_VIBRATION, **DIAG), OFF),
    "cat_event": ("Cat Event", binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_OCCUPANCY, **DIAG), OFF),
    "base_stability": ("Base Stability", binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM), {}),
}
# Settings the owner changes at run time: also min, max, step, first value.
NUMBERS = {
    "empty_box_weight": ("Empty Box Weight", dict(unit_of_measurement="g", icon="mdi:tray", device_class=DEVICE_CLASS_WEIGHT), (0, 10000, 1, 0)),
    "full_litter_weight": ("Full Litter Weight", dict(unit_of_measurement="kg", icon="mdi:tray-full", device_class=DEVICE_CLASS_WEIGHT), (0, 20, 0.1, 0)),
    "litter_change_interval": ("Litter Change Interval", dict(unit_of_measurement="d", icon="mdi:broom"), (7, 30, 1, 30)),
    "classification_threshold": ("Classification Threshold", dict(unit_of_measurement="g", icon="mdi:chart-bell-curve"), (1, 20, 0.1, 4)),
    "calibration_known_weight": ("Calibration Known Weight", dict(unit_of_measurement="g", icon="mdi:weight-kilogram"), (1000, 40000, 1, 1000)),
}
BUTTONS = {
    "reset_clean": ("Reset Clean", ButtonAction.RESET_CLEAN, dict(icon="mdi:reload")),
    "reset_deep_clean_timer": ("Reset Deep Clean Timer", ButtonAction.RESET_DEEP_CLEAN, dict(icon="mdi:reload")),
    "calibrate_scale": ("Calibrate Scale", ButtonAction.CALIBRATE, dict(icon="mdi:scale-bathroom", **CONFIG)),
}
MAINTENANCE = "maintenance"
MAINTENANCE_TYPES = ["scoop", "top_up", "deep_clean", "lifted"]

# One of each for every cat the box can know. It names them after the cats
# when it starts, so the names here only show in the compiled config.
CAT_SENSORS = {
    "weight": ("Weight", _sensor("kg", 2, "mdi:scale-bathroom", device_class=DEVICE_CLASS_WEIGHT, **MEASURED)),
    "daily_visits": ("Daily Visits", _sensor(None, 0, "mdi:eye-arrow-left", **MEASURED)),
    "daily_pees": ("Daily Pee", _sensor(None, 0, "mdi:water", **MEASURED)),
    "daily_poops": ("Daily Poops", _sensor(None, 0, "mdi:emoticon-poop", **MEASURED)),
}

# How the box reads the scale. Change these only if you know what you're
# doing: key, type, default, setter in litterbox.h.
SECONDS = cv.positive_time_period_seconds
TUNING = {
    # The scale is still again this long after the last vibration.
    "vibration_off_delay": (SECONDS, "4s"),
    # kg between two readings that count as vibration.
    "vibration_threshold": (cv.positive_float, 0.020),
    # An event is over this long after the last activity.
    "activity_off_delay": (SECONDS, "4s"),
    # kg between two readings that make the second a bad reading.
    "spike_threshold": (cv.positive_float, 4.0),
    # An event without vibration ends after this long, whatever is on the scale.
    "event_timeout": (SECONDS, "120s"),
    # A scoop: at least this long, and this much lighter (g).
    "min_clean_event_duration": (SECONDS, "30s"),
    "min_clean_event_weight": (cv.float_range(max=0), -20.0),
    # Box tracking, in g on the absolute weight. See docs/BOX_TRACKING.md.
    "box_off_tolerance": (cv.positive_float, 300.0),
    "box_empty_tolerance": (cv.positive_float, 150.0),
    "monitor_lift_threshold": (cv.positive_float, 1000.0),
    "lift_return_tolerance": (cv.positive_float, 100.0),
    "min_top_up_weight": (cv.positive_float, 300.0),
    "top_up_settle_time": (SECONDS, "30s"),
    # g the average may wander in a visit before the base counts as wobbly.
    "wobble_threshold": (cv.positive_float, 100.0),
    # Counts, the standard deviation over 5 s: a bare board noisier than this
    # isn't still. There are no grams before a calibration.
    "calibration_noise": (cv.positive_float, 250.0),
}
# fmt: on


def _entity(key, name, schema, extra):
    return {cv.Optional(key, default={CONF_NAME: name, **extra}): schema}


def _cat(value):
    """A name the box would take from add_cat (litterbox.cpp) too."""
    name = cv.string_strict(value).strip()
    if not name:
        raise cv.Invalid("A cat needs a name")
    if len(name.encode()) > 23:
        raise cv.Invalid("The name is too long: 23 bytes at most")
    if any(c in '"\\/+#' or not c.isprintable() for c in name):
        raise cv.Invalid("The name can't have quotes, line breaks or any of \\ / + #")
    taken = {entity[0].casefold() for entity in SENSORS.values()}
    if any(f"{name} {what}".casefold() in taken for what, _ in CAT_SENSORS.values()):
        raise cv.Invalid(f"One of the box's own sensors goes by '{name}'")
    return name


def _no_twins(names):
    if len({name.casefold() for name in names}) < len(names):
        raise cv.Invalid("Two cats have the same name")
    return names


def _cat_key(place, key):
    return f"cat_{place + 1}_{key}"


def _schema():
    fields = {
        cv.GenerateID(): cv.declare_id(Litterbox),
        # Raw counts, 10 a second, more for more weight. Any sensor will do.
        cv.Required(CONF_SCALE): cv.use_id(sensor.Sensor),
        cv.GenerateID(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
        # Only for a box that has no list of cats yet. From then on it keeps its
        # own, which add_cat, remove_cat and rename_cat change.
        cv.Optional(CONF_CATS, default=[]): cv.All(
            cv.ensure_list(_cat), cv.Length(max=MAX_CATS), _no_twins
        ),
    }
    for place in range(MAX_CATS):
        for key, (what, schema) in CAT_SENSORS.items():
            schema = schema.extend({cv.GenerateID(): cv.declare_id(CatSensor)})
            name = f"Cat place {place + 1} {what}"
            fields |= _entity(_cat_key(place, key), name, schema, {})
    for table, cls in (
        (SENSORS, sensor.Sensor),
        (TEXT_SENSORS, text_sensor.TextSensor),
        (BINARY_SENSORS, binary_sensor.BinarySensor),
    ):
        for key, (name, schema, extra) in table.items():
            schema = schema.extend({cv.GenerateID(): cv.declare_id(cls)})
            fields |= _entity(key, name, schema, extra)
    for key, (name, kw, _) in NUMBERS.items():
        schema = number.number_schema(Setting, **kw, **CONFIG).extend(cv.COMPONENT_SCHEMA)
        fields |= _entity(key, name, schema, {"mode": "box"})
    for key, (name, _, kw) in BUTTONS.items():
        fields |= _entity(key, name, button.button_schema(ActionButton, **kw), {})
    fields |= _entity(
        MAINTENANCE,
        "Maintenance",
        event.event_schema(event.Event, icon="mdi:broom"),
        {},
    )
    for key, (validator, default) in TUNING.items():
        fields[cv.Optional(key, default=default)] = validator
    return cv.Schema(fields).extend(cv.COMPONENT_SCHEMA)


CONFIG_SCHEMA = _schema()


def _partition_table():
    """The table made for this flash size, or for the next smaller one we have.

    Boxes keep the table they were flashed with, so a change to these files
    reaches few of them. Whatever the box stores goes in `visits`, and the
    firmware divides that up.
    """
    flash_mb = int(core.CORE.data["esp32"]["flash_size"].removesuffix("MB"))
    size = max(mb for mb in PARTITION_TABLES if mb <= flash_mb)
    return Path(__file__).parent / f"partitions-{size}mb.csv"


def _final_validate(config):
    """What the rest of the YAML has to give: a fast enough scale and room on the flash."""
    full = fv.full_config.get()
    path = full.get_path_for_id(config[CONF_SCALE])[:-1]
    interval = full.get_config_for_path(path).get(CONF_UPDATE_INTERVAL)
    # The analyzer counts readings as time.
    if interval is not None and interval.total_milliseconds != 100:
        raise cv.Invalid(
            f"'{config[CONF_SCALE]}' reads every {interval}; the litter box needs update_interval: 100ms",
            [CONF_SCALE],
        )
    if core.CORE.is_esp32:
        from esphome.components.esp32 import get_esp32_variant

        if get_esp32_variant() not in ("ESP32", "ESP32S3", "ESP32P4"):
            _LOGGER.warning(
                "%s has no hardware FPU. The visit analysis is untested on it.",
                get_esp32_variant(),
            )
        esp32 = full["esp32"]
        if esp32["flash_size"] == "2MB":
            raise cv.Invalid("The litter box needs at least 4 MB of flash")
        if isinstance(esp32.get("partitions"), list):
            raise cv.Invalid(
                "The litter box brings its own partition table. To add to it, copy one from"
                " components/litterbox/ and name that file under esp32: partitions:"
            )


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_scale(await cg.get_variable(config[CONF_SCALE])))
    cg.add(var.set_clock(await cg.get_variable(config[CONF_TIME_ID])))

    for key in SENSORS:
        cg.add(getattr(var, f"set_{key}")(await sensor.new_sensor(config[key])))
    for key in TEXT_SENSORS:
        cg.add(getattr(var, f"set_{key}")(await text_sensor.new_text_sensor(config[key])))
    for key in BINARY_SENSORS:
        cg.add(getattr(var, f"set_{key}")(await binary_sensor.new_binary_sensor(config[key])))
    for key, (_, _, (low, high, step, first)) in NUMBERS.items():
        num = await number.new_number(
            config[key], first, min_value=low, max_value=high, step=step
        )
        await cg.register_component(num, config[key])
        cg.add(getattr(var, f"set_{key}")(num))
    for key, (_, action, _) in BUTTONS.items():
        await button.new_button(config[key], var, action)
    cg.add(
        var.set_maintenance(
            await event.new_event(config[MAINTENANCE], event_types=MAINTENANCE_TYPES)
        )
    )
    for place in range(MAX_CATS):
        own = [
            await sensor.new_sensor(config[_cat_key(place, key)], what)
            for key, (what, _) in CAT_SENSORS.items()
        ]
        cg.add(var.set_cat_sensors(place, *own))
    cg.add(var.set_first_cats(config[CONF_CATS]))
    for key in TUNING:
        value = config[key]
        if isinstance(value, core.TimePeriod):
            value = value.total_seconds
        cg.add(getattr(var, f"set_{key}")(value))

    if core.CORE.is_esp32:
        from esphome.components.esp32 import add_extra_build_file

        # Does nothing when the esp32 block names a table of its own.
        add_extra_build_file("partitions.csv", _partition_table())
