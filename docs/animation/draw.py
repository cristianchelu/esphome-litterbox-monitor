"""Puts the captured cards on the timeline of docs/dashboard.svg, and draws the signal, the graphs and the gauge from data.json.

Three recorded visits and a scoop, sped up. Below what Home Assistant shows, two charts of what the device does with the signal:
it splits a visit into phases, and compares how much the weight wobbles while the cat eliminates with 4 g. The scoop empties the
counters, which is also how the loop starts.

Run by homeassistant.readme-animation in https://github.com/cristianchelu/oddware, last with 904b875
"""

import math
from datetime import date, timedelta
from statistics import mean, median

from animate import FPS, Scene, color, ease, num

HALF, COLUMN, GAP, GUTTER = 188, 384, 8, 32
NEXT = COLUMN + GUTTER
WIDTH = COLUMN + 2 * NEXT
CARDS_Y = 38
WEIGHTS_Y = CARDS_Y + 128  # Below the sensor card of a cat,
DAILY_Y = WEIGHTS_Y + 192  # and below its weights.
VISITS_Y = CARDS_Y + 192  # Below the three rows of tiles.
CARDS_END = DAILY_Y + 248
SIGNAL_Y = CARDS_END + 28
SIDE = (WIDTH - GUTTER) / 2  # Of the charts of the signal
HEIGHT = SIGNAL_Y + 228

# Home Assistant's own colors for graphs, sensor cards and gauges.
BLUE, AMBER, BROWN = "#4269d0", "#f4bd4a", "#9c6b4e"
CATS = {"jazz": AMBER, "luna": BLUE}  # Where they are compared
KINDS = {"visits": BLUE, "pee": AMBER, "poops": BROWN}  # For every cat
AXES = {"jazz": (5.5, 7.5), "luna": (3.5, 5.5)}  # Kilograms. As tall for both, so that a gram looks the same.
TEAL, ORANGE = "#009688", "#ff9800"
HANDS = "#00695c", "#80cbc4"  # The scoop, in light and dark: not a cat, and readable on teal.
RED, YELLOW, GREEN = "#db4437", "#ffa600", "#43a047"

SECONDS, RESET = 28.0, 0.5  # Before a loop ends, back to how it started.
THRESHOLD = 4  # Grams, SA_URINATION_STD_DEV_THRESHOLD_G in state_analyzer.h


def visit(start, trace, cat, kind, weight, waste):
    """When it happens, and what the sensors say after it."""
    return {
        "from": start, "to": start + 4, "done": start + 4.9, "until": start + 7.1,
        "trace": trace, "cat": cat, "type": kind, "weight": weight, "waste": waste,
    }  # fmt: skip


VISITS = [
    visit(0.4, "jazz_pee", "jazz", "urination", "6.36", 54),
    visit(7.8, "luna_pee", "luna", "urination", "4.71", 120),
    visit(15.2, "luna_poop", "luna", "defecation", "4.66", 158),
]
SCOOP = {"trace": "scoop", "from": 22.6, "to": 25.4, "done": 25.5, "until": SECONDS - RESET}
STILL = 1  # The visit to show without animation.


def anchor(text, piece):
    return piece.get("anchor", "")


# ---- drawing


def css(d, prop, value, opacity=1, dark=None, dark_opacity=None):
    if isinstance(value, tuple):
        value, dark = value
    return d.css_class(prop, (value, opacity), (dark or value, opacity if dark_opacity is None else dark_opacity))


def write(d, like, text, dx=0, dy=0, x=None, top=None, size=None, align=""):
    """`text` in the style of a captured one, in its place or at `x` and `top`."""
    pair = []
    for piece in like:
        s = size or piece["size"]
        left = piece["xs"][0] if x is None else x
        weight = 500 if piece["weight"] >= 500 else 400
        width = [d.advance(weight, c, s) for c in text]
        left -= {"m": sum(width) / 2, "e": sum(width)}.get(align, 0)
        xs = [left + sum(width[:i]) for i in range(len(text))]
        pair.append({**piece, "s": text, "xs": xs, "size": s, "h": piece["h"] * s / piece["size"], "top": piece["top"] if top is None else top, "anchor": align})
    return d.piece(*pair, dx, dy)


def round_icons(d):
    """The circles behind the icons of tiles, which are captured as squares."""
    for captures in (d.light, d.dark):
        for name in ("replace", "scoop"):
            for piece in captures[name]["out"]:
                if piece["k"] == "box" and piece["w"] == 36:
                    piece["rad"] = [18] * 4


def find(d, name, kind, nth=0):
    return [pair for pair in d.pairs(name) if pair[0]["k"] == kind][nth]


def without(d, name, dx, dy, *skip):
    """A card without some of its pieces."""
    return "".join(d.piece(l, k, dx, dy) for l, k in d.pairs(name) if not any(l is s for s, _ in skip))


def line(points):
    """Line segments, relative and in tenths, which is a lot shorter."""
    out, last = "", None
    for x, y in points:
        x, y = round(x, 1), round(y, 1)
        out += f"M{num(x, 1)} {num(y, 1)}" if last is None else f"l{num(x - last[0], 1)} {num(y - last[1], 1)}"
        last = x, y
    return out


def smooth(points):
    """Like the graphs of Home Assistant's sensor card: curves through the middles."""
    (x, y), *rest = points
    out = f"M{num(x, 1)} {num(y, 1)}"
    for x1, y1 in rest:
        out += f"Q{num(x, 1)} {num(y, 1)} {num((x + x1) / 2, 1)} {num((y + y1) / 2, 1)}"
        x, y = x1, y1
    return out + f"L{num(x, 1)} {num(y, 1)}"


def stroke(d, path, value, width=1.5, opacity=1, extra=""):
    return f'<path d="{path}" class="n {css(d, "stroke", value, opacity)}" stroke-width="{num(width)}" stroke-linejoin="round" stroke-linecap="round"{extra}/>'


def ink(d, prop="stroke", opacity=1):
    """The color of text, for the charts of the signal."""
    return css(d, prop, "#141414", opacity, "#e1e1e1")


def move(scene, svg, points, still=0, axis="X", steps_per_px=2):
    """Moves by these offsets, from second to second."""
    shift = f"{num(still)} 0" if axis == "X" else f"0 {num(still)}"
    animated = scene._animate(points, lambda v: f"transform:translate{axis}({num(v)}px)", steps_per_px)
    return f'<g transform="translate({shift})"{animated}>{svg}</g>'


def reveal(scene, svg, name, x, w, start, end, still):
    """Appears from left to right. The clip moves one way and what's in it the other, so it works on any background."""
    points = [(0, -w), (start, -w), (end, 0), (SECONDS, 0)]
    inner = move(scene, svg, [(t, -v) for t, v in points], 0 if still else w)
    return move(scene, f'<g clip-path="url(#{name})">{inner}</g>', points, 0 if still else -w)


def clip(name, x, y, w, h, rx=0):
    return f'<clipPath id="{name}"><rect x="{num(x)}" y="{num(y)}" width="{num(w)}" height="{num(h)}" rx="{rx}"/></clipPath>'


def grid(d, x, y, w, h=None):
    """A line of a graph, across or down."""
    path = f"M{num(x)} {num(y)}" + (f"h{num(w)}" if h is None else f"v{num(h)}")
    return f'<path d="{path}" class="n {css(d, "stroke", "#000", 0.12, "#fff", 0.12)}"/>'


# ---- values that change


def steps(scene, looks, still, reset=SECONDS - RESET):
    """`looks` are (second, svg), each visible until the next one. The first one also comes back at the end."""
    svg = ""
    looks = [(round(start * FPS) / FPS, look) for start, look in looks]  # On a frame, so that two never mix.
    reset = round(reset * FPS) / FPS
    for i, (start, look) in enumerate(looks):
        end = looks[i + 1][0] if i + 1 < len(looks) else reset
        when = [(start, end)] if i else [(0, end), (reset, SECONDS)]
        svg += scene.show(look, *when, still=i == still, fade=1 / FPS)
    return svg


def flash(d, scene, seconds, x, y, w, h):
    """An outline that lights up when a card changes."""
    points = [(0, 0)]
    for second in seconds:
        points += [(second - 0.05, 0), (second + 0.1, 1), (second + 0.5, 1), (second + 1.3, 0)]
    box = f'<rect x="{num(x + 0.75)}" y="{num(y + 0.75)}" width="{num(w - 1.5)}" height="{num(h - 1.5)}" rx="11.25" class="n {css(d, "stroke", TEAL)}" stroke-width="1.5"/>'
    return scene.fade(box, [*points, (SECONDS, 0)], 0)


def count(start, before, after, n=8, seconds=0.5):
    return [(start + seconds * i / n, round(before + (after - before) * ease(i / n))) for i in range(1, n + 1)]


# ---- the signal

PLOT = {"x": 44, "y": SIGNAL_Y + 34, "w": SIDE - 44, "h": 188, "low": -0.35, "high": 7.4}
ZOOM = {"x": SIDE + GUTTER, "y": PLOT["y"], "w": SIDE - 46, "h": 110, "grams": 20}
METER = {"x": ZOOM["x"], "y": PLOT["y"] + 146, "w": ZOOM["w"], "grams": 10}
STRIP = 8  # How far above the plot the phases are marked.
LIFT = {"low": -5.5, "high": 2.5}  # Instead of those of PLOT, for the scoop.
LEVEL = {"low": -450, "high": 110}  # Grams, the part of it that is zoomed in on.


def second(v, sample, length):
    return v["from"] + (v["to"] - v["from"]) * sample / (length - 1)


def note(d, text, x, top, size=12, align="", bold=False):
    """A label, in the font that is there already."""
    return write(d, find(d, "waste", "text", 0 if bold else 1), text, x=x, top=top, size=size, align=align)


def at_y(kg, scale=PLOT):
    return PLOT["y"] + PLOT["h"] * (scale["high"] - kg) / (scale["high"] - scale["low"])


def signal(d, scene, data):
    """Not cards: this is what happens on the device, before Home Assistant hears about it."""
    x0, w = PLOT["x"], PLOT["w"]
    x, y, wide, h = (ZOOM[k] for k in "xywh")
    scene.add(f'<rect x="{x}" y="{y}" width="{wide}" height="{h}" class="{css(d, "fill", TEAL, 0.18, dark_opacity=0.3)}"/>')

    # The scales are different for the scoop.
    axes = zero(d, at_y(0))
    for name, stored in (("jazz", 6.36), ("luna", 4.66)):
        axes += f'<path d="M{x0} {num(at_y(stored))}h{w}" class="n {css(d, "stroke", CATS[name], 0.75)}" stroke-dasharray="2 5"/>'
        axes += note(d, name.title(), x0 - 8, at_y(stored) - 8, 13, "e", bold=True)
    axes += limits(d, {f"+{THRESHOLD} g": zoom_y(THRESHOLD), f"\u2212{THRESHOLD} g": zoom_y(-THRESHOLD)})
    start, end = SCOOP["from"] - 0.2, SCOOP["until"]
    scene.add(scene.show(axes + meter(d, scene), (0, start), (end, SECONDS), still=True))

    for i, v in enumerate(VISITS):
        zoom(d, scene, data, v, i == STILL)
        weigh(d, scene, v, data["traces"][v["trace"]], CATS[v["cat"]], PLOT, i == STILL)
    scoop(d, scene, data)
    return clip("w", PLOT["x"], PLOT["y"] - STRIP - 4, PLOT["w"], PLOT["h"] + STRIP + 8) + clip("z", x, y, wide, h)


def zero(d, y):
    return f'<path d="M{PLOT["x"]} {num(y)}h{PLOT["w"]}" class="n {ink(d, opacity=0.35)}"/>' + note(d, "0 kg", PLOT["x"] - 8, y - 7, 12, "e")


def limits(d, lines):
    """Dashed lines across the zoomed in part, with what they stand for."""
    x, w = ZOOM["x"], ZOOM["w"]
    path = "".join(f"M{x} {num(y)}h{w}" for y in lines.values())
    return f'<path d="{path}" class="n {ink(d, opacity=0.6)}" stroke-dasharray="4 4"/>' + "".join(note(d, text, x + w + 6, y - 7) for text, y in lines.items())


def phases(d, scene, v, recorded, still):
    """Names every phase when the graph gets to it, with a line to it, as some last only a moment. Returns the marks, to reveal with the graph."""
    y, length = PLOT["y"], recorded["length"]
    marks, labels = "", []
    for i, (state, a, b) in enumerate(recorded["states"]):
        left, right = (PLOT["x"] + PLOT["w"] * s / (length - 1) for s in (a, b))
        chosen = state == "eliminating"
        look = css(d, "fill", TEAL) if chosen else ink(d, "fill", 0.45)
        marks += f'<rect x="{num(left + 0.5)}" y="{y - STRIP}" width="{num(max(right - left - 1, 1.5))}" height="4" class="{look}"/>'
        if chosen:
            marks += f'<rect x="{num(left)}" y="{y}" width="{num(right - left)}" height="{PLOT["h"]}" class="{css(d, "fill", TEAL, 0.18, dark_opacity=0.3)}"/>'
        else:
            marks += f'<path d="M{num(right)} {y}v{PLOT["h"]}" class="n {ink(d, opacity=0.15)}"/>' if i < len(recorded["states"]) - 1 else ""
        text = state.capitalize()
        size = sum(d.advance(500 if chosen else 400, c, 12) for c in text)
        labels.append({"text": text, "bold": chosen, "at": (left + right) / 2, "x": (left + right) / 2, "half": size / 2, "from": second(v, (a + b) / 2, length)})
    # Next to each other where the phases are too short.
    for _ in range(500):
        for one, two in zip(labels, labels[1:]):
            over = one["x"] + one["half"] + 9 - (two["x"] - two["half"])
            if over > 0:
                one["x"], two["x"] = one["x"] - over / 2, two["x"] + over / 2
        for label in labels:
            label["x"] = min(max(label["x"], label["half"]), SIDE - label["half"])
    for label in labels:
        svg = note(d, label["text"], label["x"], y - 34 + 0.7 * label["bold"], 12, "m", bold=label["bold"])
        svg += f'<path d="M{num(label["x"])} {y - 18}L{num(label["at"])} {y - STRIP - 1}" class="n {ink(d, opacity=0.45)}"/>'
        scene.add(scene.show(svg, (label["from"], v["until"]), still=still))
    return marks


def weigh(d, scene, v, recorded, tint, scale, still):
    """The weight during a visit or a scoop, as it is recorded."""
    x0, w = PLOT["x"], PLOT["w"]
    length, points = recorded["length"], recorded["points"]
    path = line([(x0 + w * i / (length - 1), at_y(g / 1000, scale)) for i, g in points])
    marks = phases(d, scene, v, recorded, still)
    scene.add(scene.show(reveal(scene, marks + stroke(d, path, tint, 1.5), "w", x0, w, v["from"], v["to"], still), (v["from"], v["until"]), still=still))

    def average(sample):
        near = [g for i, g in points if abs(i - sample) <= length * 0.006]
        return mean(near) if near else min(points, key=lambda p: abs(p[0] - sample))[1]

    n = round((v["to"] - v["from"]) * FPS)
    down = [(v["from"] + i / FPS, at_y(average((length - 1) * i / n) / 1000, scale)) for i in range(n + 1)]
    dot = f'<circle r="4" class="{css(d, "fill", tint)}"/>'
    dot = move(scene, dot, [(0, down[0][1]), *down, (SECONDS, down[-1][1])], down[-1][1], "Y")
    dot = move(scene, dot, [(0, x0), (v["from"], x0), (v["to"], x0 + w), (SECONDS, x0 + w)], x0 + w)
    scene.add(scene.show(dot, (v["from"], v["to"])))


def zoom_y(grams):
    return ZOOM["y"] + ZOOM["h"] / 2 * (1 - grams / ZOOM["grams"])


def zoom(d, scene, data, v, still):
    """The elimination, some 200 times taller, and the 4 g rule.

    The firmware takes the weight's deviation from the mean of each second, and compares the median of these with the threshold.
    """
    recorded, tint = data["traces"][v["trace"]], CATS[v["cat"]]
    x, y, w, h = (ZOOM[k] for k in "xywh")
    b = next(b for state, _, b in recorded["states"] if state == "eliminating")
    right, bottom = PLOT["x"] + PLOT["w"] * b / (recorded["length"] - 1), PLOT["y"] + PLOT["h"]
    opened = second(v, b, recorded["length"]) + 0.1  # Right after the cat is done.

    lens = f'<path d="M{num(right)} {PLOT["y"]}L{x} {y}V{y + h}L{num(right)} {bottom}z" class="{css(d, "fill", TEAL, 0.07, dark_opacity=0.12)}"/>'
    lens += f'<path d="M{num(right)} {PLOT["y"]}L{x} {y}M{num(right)} {bottom}L{x} {y + h}" class="n {css(d, "stroke", TEAL, 0.6)}"/>'
    scene.add(scene.show(lens, (opened, v["until"]), still=still))

    wobble = recorded["wobble"]
    path = line([(x + w * i / (len(wobble) - 1), zoom_y(g)) for i, g in enumerate(wobble)])
    scene.add(scene.show(reveal(scene, stroke(d, path, tint, 1.5), "z", x, w, opened + 0.1, opened + 1.1, still), (opened, v["until"]), still=still))

    typical = median(math.sqrt(mean(g * g for g in wobble[i : i + 10])) for i in range(0, len(wobble), 10))
    assert (typical < THRESHOLD) == (v["type"] == "urination"), v["trace"]
    mx, my, end = METER["x"], METER["y"], METER["w"] * typical / METER["grams"]
    needle = f'<circle cx="{mx}" cy="{my}" r="6" class="{css(d, "fill", tint)}"/>'
    slide = [(0, 0), (v["to"] + 0.2, 0), *[(v["to"] + 0.2 + 0.6 * k / 12, end * ease(k / 12)) for k in range(13)], (SECONDS, end)]
    scene.add(scene.show(move(scene, needle, slide, end if still else 0), (opened, v["until"]), still=still))
    value = note(d, f"{typical:.1f} g", mx + end, my - 25, 13, "m", bold=True)
    scene.add(scene.show(value, (v["done"] - 0.1, v["until"]), still=still))


def meter(d, scene):
    """Urination on one side of 4 g, defecation on the other. The side a visit ends up on lights up."""
    x, y, w = METER["x"], METER["y"], METER["w"]
    svg, split = "", x + w * THRESHOLD / METER["grams"]
    for start, stop, name in ((x, split - 3, "urination"), (split + 3, x + w, "defecation")):
        track, center = f"M{num(start)} {y}H{num(stop)}", (start + stop) / 2
        won = [(v["done"], v["until"]) for v in VISITS if v["type"] == name]
        lost = list(zip([0] + [b for _, b in won], [a for a, _ in won] + [SECONDS]))
        still = VISITS[STILL]["type"] == name
        plain = f'<path d="{track}" class="n {ink(d, opacity=0.3)}" stroke-width="4"/>' + note(d, name.title(), center, y + 9, 14, "m")
        lit = f'<path d="{track}" class="n {css(d, "stroke", TEAL)}" stroke-width="4"/>' + note(d, name.title(), center, y + 9, 14, "m", bold=True)
        svg += scene.show(plain, *lost, still=not still, fade=1 / FPS) + scene.show(lit, *won, still=still, fade=1 / FPS)
    svg += f'<path d="M{num(split)} {y - 9}v18" class="n {ink(d)}" stroke-width="2"/>' + note(d, f"{THRESHOLD} g", split, y - 25, 13, "m", bold=True)
    return svg + note(d, "How much the weight wobbles within a second", x + w / 2, y + 31, 12, "m")


def scoop(d, scene, data):
    """Every scoopful leaves the box a little lighter. That is hard to see next to the box being lifted, so it is zoomed in on."""
    recorded, during = data["traces"]["scoop"], (SCOOP["from"], SCOOP["until"])
    length, points = recorded["length"], recorded["points"]
    x, y, w, h = (ZOOM[k] for k in "xywh")
    x0, right = PLOT["x"], PLOT["x"] + PLOT["w"]
    top, bottom = (at_y(LEVEL[k] / 1000, LIFT) for k in ("high", "low"))

    def level(grams):
        return y + h * (LEVEL["high"] - grams) / (LEVEL["high"] - LEVEL["low"])

    lighter = -points[-1][1]
    look = f'<rect x="{x0}" y="{num(top)}" width="{PLOT["w"]}" height="{num(bottom - top)}" class="{css(d, "fill", TEAL, 0.18, dark_opacity=0.3)}"/>'
    look += f'<path d="M{right} {num(top)}L{x} {y}V{y + h}L{right} {num(bottom)}z" class="{css(d, "fill", TEAL, 0.07, dark_opacity=0.12)}"/>'
    look += f'<path d="M{right} {num(top)}L{x} {y}M{right} {num(bottom)}L{x} {y + h}" class="n {css(d, "stroke", TEAL, 0.6)}"/>'
    look += zero(d, at_y(0, LIFT)) + limits(d, {"0 g": level(0), f"\u2212{lighter} g": level(-lighter)})
    scene.add(scene.show(look, during))
    weigh(d, scene, SCOOP, recorded, HANDS, LIFT, False)
    path = line([(x + w * i / (length - 1), level(g)) for i, g in points])
    scene.add(scene.show(reveal(scene, stroke(d, path, HANDS, 1.5), "z", x, w, SCOOP["from"], SCOOP["to"], False), during))

    # What is gone so far: the usual weight around this moment, without the hands and the lifting.
    looks, gone = [(0, ""), (SCOOP["from"], 0)], 0
    for tick in range(1, 15):
        sample = (length - 1) * tick / 14
        gone = min(lighter, max(gone, round(-median(g for i, g in points if abs(i - sample) <= 45)))) if tick < 14 else lighter
        looks.append((SCOOP["from"] + (SCOOP["to"] - SCOOP["from"]) * tick / 14, gone))
    center = x + w / 2
    scene.add(steps(scene, [(t, g if g == "" else note(d, f"{g} g lighter", center, METER["y"] - 16, 20, "m", bold=True)) for t, g in looks], 0))
    rule = note(d, "At least 20 g lighter, and it was not a cat: a scoop", center, METER["y"] + 14, 13, "m")
    scene.add(scene.show(rule, (SCOOP["done"], SCOOP["until"])))


# ---- the cards


def bar(d, scene, x, base, w, unit, value, tint, seconds=(), radius=2.5):
    """A bar like Home Assistant's. It gets one more at each of these seconds."""
    if not value:
        return f'<path d="M{num(x)} {num(base - 0.75)}h{num(w)}" class="n {css(d, "stroke", tint)}" stroke-width="1.5"/>' if w > 6 else ""
    size, r = value * unit, radius
    svg = (
        f'<path d="M{num(x)} {num(base)}v{num(r - size)}a{r} {r} 0 0 1 {r}-{r}h{num(w - 2 * r)}a{r} {r} 0 0 1 {r} {r}v{num(size - r)}z" '
        f'class="{css(d, "fill", tint, 0.5)} {css(d, "stroke", tint)}"' + (' stroke-width="1.5"' if w > 6 else "") + "/>"
    )
    if not seconds:
        return svg
    down = full = len(seconds) * unit
    points = [(0, down)]
    for start in seconds:
        points += [(start + 0.5 * k / 8, down - unit * ease(k / 8)) for k in range(9)]
        down -= unit
    points += [(SECONDS - RESET, 0), (SECONDS - RESET + 0.05, full), (SECONDS, full)]
    shown = sum(start <= VISITS[STILL]["done"] for start in seconds)
    return scene.slide(svg, points, (len(seconds) - shown) * unit)


def legend(d, name, y, tints):
    """The legend of a captured chart, in other colors."""
    pieces = [pair for pair in d.pairs(name) if pair[0]["k"] != "box" and not pair[0].get("s", "").startswith("More")]
    tints, svg = iter(tints), ""
    for pair in pieces:
        if pair[0]["k"] == "icon":
            tint = next(tints)
            rgb = [int(tint[i : i + 2], 16) for i in (1, 3, 5)]
            pair = [{**piece, "color": [*rgb, piece["color"][3]]} for piece in pair]
        svg += d.piece(*pair, 0, y)
    return svg


def cats(d, scene, data):
    """A column for each cat: what it weighs, for months, and what it did in the last days."""
    clips = ""
    for i, name in enumerate(CATS):
        mine = [v for v in VISITS if v["cat"] == name]
        scene.add(d.card(f"{name}-heading", i * NEXT, 0))
        clips += weight(d, scene, data, name, i * NEXT, mine)
        weights_chart(d, scene, data, name, i * NEXT)
        clips += daily_chart(d, scene, data, name, i * NEXT, mine)
    return clips


def weight(d, scene, data, name, x, mine):
    """The last seven days, up to the weight of now."""
    y, value, history = CARDS_Y, find(d, name, "text", 1), data["week_weight"][name]
    scene.add(without(d, name, x, y, value))
    low = AXES[name][0] + (0.6 if name == "jazz" else 0.8)

    def look(kg):
        points = [(x + 1 + (COLUMN - 2) * j / len(history), y + 116 - 72 * (v - low)) for j, v in enumerate([*history, float(kg)])]
        path = smooth(points)
        fill = f'<path d="{path}V{y + 120}H{x}z" class="{css(d, "fill", ORANGE, 0.15)}"/>'
        return f'<g clip-path="url(#g{name})">{fill}{stroke(d, path, ORANGE, 2, 0.85)}</g>' + write(d, value, kg, x, y)

    looks = [(0, f"{history[-1]:.2f}")] + [(v["done"], v["weight"]) for v in mine]
    still = sum(v["done"] <= VISITS[STILL]["done"] for v in mine)
    scene.add(steps(scene, [(t, look(kg)) for t, kg in looks], still))
    scene.add(flash(d, scene, [v["done"] for v in mine], x, y, COLUMN, 120))
    return clip(f"g{name}", x + 1, y + 1, COLUMN - 2, 118, 11)


def weights_chart(d, scene, data, name, left):
    """Months of weights."""
    scene.add(d.background("chart", left, WEIGHTS_Y, 184))
    label, daily = find(d, "waste", "text", 1), data["daily_weight"]
    x0, y0, w, h = left + 48, WEIGHTS_Y + 38, 319, 109
    low, high = AXES[name]
    count_days, first = len(daily[name]), date.fromisoformat(daily["start"])

    def at(kg):
        return y0 + h * (high - kg) / (high - low)

    scene.add(write(d, label, "kg", x=x0, top=y0 - 17))
    for half in range(round(low * 2), round(high * 2) + 1):
        scene.add(grid(d, x0, at(half / 2), w), write(d, label, f"{half / 2:.1f}", x=x0 - 8, top=at(half / 2) - 7, align="e"))
    for i in range(count_days):
        day = first + timedelta(i)
        if day.day == 1:
            x = x0 + w * i / (count_days - 1)
            scene.add(grid(d, x, y0, 0, h), write(d, label, day.strftime("%B"), x=x, top=y0 + h + 7, align="m"))
    points = [(x0 + w * i / (count_days - 1), at(kg)) for i, kg in enumerate(daily[name])]
    scene.add(stroke(d, line(points), CATS[name], 1.5))


def daily_chart(d, scene, data, name, left, mine):
    """Visits, pees and poops per day. The bars grow when a visit ends. The visits are the last days of those of the month."""
    daily = {"visits": data["daily_visits"][name][-5:], **data["daily_types"][name]}
    grows = {
        "visits": [v["done"] for v in mine],
        "pee": [v["done"] for v in mine if v["type"] == "urination"],
        "poops": [v["done"] for v in mine if v["type"] == "defecation"],
    }
    assert all(len(grows[kind]) == daily[kind][-1] for kind in KINDS), f"what {name} did today is not what the animation shows"
    assert all(p + q <= v for v, p, q in zip(*daily.values(), strict=True)), name
    scene.add(d.background("daily", left, DAILY_Y))
    scene.add(f'<g transform="translate({left} 0)">{legend(d, "daily", DAILY_Y - 24, KINDS.values())}</g>')
    label, last, high = find(d, "waste", "text", 1), date.fromisoformat(data["daily_visits"]["end"]), 4  # For both cats
    assert max(daily["visits"]) <= high, name
    x0, y0, w, h = left + 36, DAILY_Y + 37, 330, 137
    base, unit, step = y0 + h, h / high, w / 5
    for tick in range(high + 1):
        scene.add(grid(d, x0, base - tick * unit, w), write(d, label, str(tick), x=x0 - 8, top=base - tick * unit - 7, align="e"))
    svg = ""
    for day in range(5):
        middle = x0 + step * (day + 0.5)
        scene.add(grid(d, middle, y0, 0, h), write(d, label, f"{last - timedelta(4 - day):%a}", x=middle, top=base + 6, align="m"))
        for i, (kind, tint) in enumerate(KINDS.items()):
            svg += bar(d, scene, middle - 25 + 17.3 * i, base, 15.4, unit, daily[kind][day], tint, grows[kind] if day == 4 else [])
    scene.add(f'<g clip-path="url(#y{name})">{svg}</g>')
    scene.add(flash(d, scene, grows["visits"], left, DAILY_Y, COLUMN, 248))
    return clip(f"y{name}", x0, y0 - 4, w, h + 4)


def gauge(d, scene, x, y, lighter):
    """How much litter is left. The needle drops when a scoop takes some along with the waste."""
    cx, cy, r, width = x + HALF / 2, y + 69, 48, 14.7
    low, high = 2, 7.5
    scene.add(d.background("waste", x, y, 120))

    def point(kg, radius=r):
        angle = math.pi * (kg - low) / (high - low)
        return cx - radius * math.cos(angle), cy - radius * math.sin(angle)

    for a, b, tint in ((low, 2.75, RED), (2.75, 4, YELLOW), (4, high, GREEN)):
        (x1, y1), (x2, y2) = point(a), point(b)
        scene.add(f'<path d="M{num(x1)} {num(y1)}A{r} {r} 0 0 1 {num(x2)} {num(y2)}" class="n {css(d, "stroke", tint)}" stroke-width="{width}"/>')
    text, back = find(d, "jazz", "text", 1), find(d, "jazz", "box")

    def look(kg):
        angle = 180 * (kg - low) / (high - low)
        needle = (
            f'<path d="M-34-3L-40-1A1 1 0 0 0-40 1L-34 3A2 2 0 0 0-34-3z" transform="translate({num(cx)} {num(cy)}) rotate({num(angle)}) scale({num(r / 40)})" '
            f'class="{d.fill(*text)} {d.css_class("stroke", color(back[0]["bg"]), color(back[1]["bg"]))}"/>'
        )
        return needle + write(d, text, f"{kg:.1f} kg", x=cx, top=cy - 20, size=23, align="m")

    done = SCOOP["done"]
    scene.add(steps(scene, [(0, look(4.5)), (done, look(4.5 - (lighter - VISITS[-1]["waste"]) / 1000))], 0), flash(d, scene, [done], x, y, HALF, 120))
    scene.add(write(d, find(d, "waste", "text", 1), "Litter remaining", x=cx, top=y + 85, size=14, align="m"))


def litterbox(d, scene, data):
    active = [(v["from"], v["to"]) for v in [*VISITS, SCOOP]]
    quiet = [(a, b) for a, b in zip([0] + [b for _, b in active], [a for a, _ in active] + [SECONDS])]
    left = [pair for pair in d.pairs("litterbox-off") if pair[0].get("x", pair[0].get("xs", [0])[0]) < 180]
    scene.add("".join(d.piece(l, k, 2 * NEXT, 0) for l, k in left))
    for name, when in (("litterbox-off", quiet), ("litterbox-on", active)):
        badges = [pair for pair in d.pairs(name) if pair[0].get("x", pair[0].get("xs", [0])[0]) >= 180]
        scene.add(scene.show("".join(d.piece(l, k, 2 * NEXT, 0) for l, k in badges), *when, still=name == "litterbox-off", fade=0.04))

    x, y, next_x = 2 * NEXT, CARDS_Y, 2 * NEXT + HALF + GAP
    after, scooped = [v["done"] for v in VISITS], SCOOP["done"]

    text = find(d, "waste", "text", 1)
    looks, last, still = [(0, 0)], 0, 0
    for i, visit in enumerate(VISITS):
        looks += count(after[i], last, visit["waste"])
        last = visit["waste"]
        still = len(looks) - 1 if i == STILL else still
    looks += count(scooped, last, 0)
    scene.add(without(d, "waste", x, y, text), steps(scene, [(t, write(d, text, f"{g}\u00a0g", x, y)) for t, g in looks], still))
    scene.add(flash(d, scene, [*after, scooped], x, y, HALF, 56))

    y += 56 + GAP
    text = find(d, "visits", "text", 1)
    looks = [(0, "0"), *[(t, str(i + 1)) for i, t in enumerate(after)], (scooped, "0")]
    scene.add(without(d, "visits", x, y, text), steps(scene, [(t, write(d, text, s, x, y)) for t, s in looks], STILL + 1))
    scene.add(flash(d, scene, [*after, scooped], x, y, HALF, 56))
    gauge(d, scene, next_x, CARDS_Y, -data["traces"]["scoop"]["points"][-1][1])

    y += 56 + GAP
    text = find(d, "scoop", "text", 1)
    scene.add(d.card("replace", x, y), without(d, "scoop", next_x, y, text))
    scene.add(steps(scene, [(0, d.piece(*text, next_x, y)), (scooped, write(d, text, "Now", next_x, y))], 0))
    scene.add(flash(d, scene, [scooped], next_x, y, HALF, 56))
    return visits_chart(d, scene, data, x)


def visits_chart(d, scene, data, left):
    """Visits per day of both cats, for a month."""
    height, tints = CARDS_END - VISITS_Y, {name: CATS[name] for name in ("luna", "jazz")}
    scene.add(d.background("chart", left, VISITS_Y))
    scene.add(f'<g transform="translate({left} 0)">{legend(d, "chart", CARDS_END - 272, tints.values())}</g>')
    label, daily = find(d, "waste", "text", 1), data["daily_visits"]
    x0, y0, w, h, high = left + 36, VISITS_Y + 37, 330, height - 111, 15
    base, unit = y0 + h, h / high
    for tick in range(0, high + 1, 3):
        scene.add(grid(d, x0, base - tick * unit, w), write(d, label, str(tick), x=x0 - 8, top=base - tick * unit - 7, align="e"))
    count_days = len(daily["jazz"])
    last, step, bars = date.fromisoformat(daily["end"]), w / count_days, ""
    for i in range(count_days):
        middle = x0 + step * (i + 0.5)
        if i % 7 == count_days % 7:
            day = last - timedelta(count_days - 1 - i)
            scene.add(grid(d, middle, y0, 0, h), write(d, label, f"{day:%b} {day.day}", x=middle, top=base + 6, align="m"))
        for j, (name, tint) in enumerate(tints.items()):
            today = [v["done"] for v in VISITS if v["cat"] == name] if i == count_days - 1 else []
            bars += bar(d, scene, middle - 4 + 4.4 * j, base, 3.6, unit, daily[name][i], tint, today, 1.2)
    scene.add(f'<g clip-path="url(#v)">{bars}</g>')
    return clip("v", x0, y0 - 4, w, h + 4)


def draw(d):
    data = d.load("data")
    round_icons(d)
    scene = Scene(d, SECONDS)
    clips = cats(d, scene, data) + litterbox(d, scene, data) + signal(d, scene, data)
    return d.svg(
        [scene],
        WIDTH,
        HEIGHT,
        "Home Assistant dashboard of the litterbox monitor",
        "Three recorded litterbox visits and a scoop, sped up. After each visit the Home Assistant cards update: for Jazz and for Luna the weight, and "
        "the visits, pees and poops of the day, and for the litterbox the waste weight and the visits since the last scoop. Below them, a chart of the weight on the scale "
        "marks the phases of the visit: entering, occupied, eliminating, occupied and gap. A second chart zooms in on the elimination and "
        "compares how much the weight wobbles there with 4 grams: 1.3 and 1.6 grams are urination, 6.8 grams is defecation. "
        "The scoop leaves the box 368 grams lighter, and sets the waste weight and the visits back to zero.",
        clips,
    )
