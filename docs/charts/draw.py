"""Draws the diagrams and charts of docs/POOPSENSE.md and docs/BOX_TRACKING.md, in light and dark.

    python3 docs/charts/draw.py <homeassistant.readme-animation folder>

Colors and fonts are handled by that tool, from https://github.com/cristianchelu/oddware (last with 904b875).

The charts come from data.json. It has three recorded visits as state_analyzer.h sees them: the weight in grams by sample, 10 a second and thinned to what
fits in a chart, the phases, and the standard deviation of every second. The histogram counts visits by 0.25 g of it.

box.json has the recordings for BOX_TRACKING.md: two visits of one cat with the 10 s average of wobble_meter.h, its score and the
doubt after each visit of a week, and a litter change in absolute grams with the states and plateaus of BoxMonitor.
"""

import json
import math
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, sys.argv[1])
from animate import Drawing, num  # noqa: E402

HERE = Path(__file__).parent
INK, TEAL, BLUE = ("#141414", "#e1e1e1"), ("#009688", "#009688"), ("#4269d0", "#6e8fe8")
KINDS = {"urination": ("#d98e00", "#f4bd4a"), "defecation": ("#965a28", "#c98a58")}
BAD = ("#c8402f", "#f07a68")
THRESHOLD, STILL = 4, 15.8  # Grams, from state_analyzer.h
WIDTH, LEFT, RIGHT = 840, 52, 96
SPAN = WIDTH - LEFT - RIGHT


class Chart:
    def __init__(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "captures.json").write_text('{"light": {}, "dark": {}}')
            self.d = Drawing(folder)
        self.parts = []

    def svg(self):
        return "".join(self.parts)

    def css(self, prop, value, opacity=1, dark=None):
        return self.d.css_class(prop, (value[0], opacity), (value[1], opacity if dark is None else dark))

    def path(self, path, value, opacity=1, width=1, extra=""):
        self.parts.append(f'<path d="{path}" class="n {self.css("stroke", value, opacity)}" stroke-width="{width}" stroke-linejoin="round"{extra}/>')

    def rect(self, x, y, w, h, value, opacity=1, dark=None):
        self.parts.append(f'<rect x="{num(x)}" y="{num(y)}" width="{num(w)}" height="{num(h)}" class="{self.css("fill", value, opacity, dark)}"/>')

    def text(self, text, x, y, align="", bold=False, size=12, opacity=1):
        """`y` is the middle of the line."""
        weight = 500 if bold else 400
        self.d.letters[weight].update(text)
        classes = " ".join(filter(None, [self.css("fill", INK, opacity), align, "b" if bold else ""]))
        self.parts.append(f'<text x="{num(x)}" y="{num(y + size * 0.36)}" font-size="{size}" class="{classes}">{text}</text>')

    def width(self, text, bold=False, size=12):
        return sum(self.d.advance(500 if bold else 400, c, size) for c in text)

    def save(self, name, height, title, description):
        svg = self.d.svg([self], WIDTH, height, title, description)
        (HERE.parent / name).write_text(svg)
        print(f"{name}: {len(svg.encode()) / 1000:.0f} kB")


def line(points):
    return "M" + "L".join(f"{num(x, 1)} {num(y, 1)}" for x, y in points)


def states():
    """The transitions of StateAnalyzer::process_sample. Two rare shortcuts, between eliminating and gap, are left out."""
    c = Chart()
    top, low, wide, tall = 26, 148, 116, 44
    at = {"EMPTY": (60, top), "ENTERING": (290, top), "OCCUPIED": (535, top), "ELIMINATING": (780, top), "GAP": (290, low)}
    for name, (x, y) in at.items():
        value, fill = (TEAL, (0.14, 0.26)) if name == "ELIMINATING" else (INK, (0.05, 0.08))
        classes = f'{c.css("fill", value, *fill)} {c.css("stroke", value, 1 if value is TEAL else 0.45)}'
        c.parts.append(f'<rect x="{num(x - wide / 2)}" y="{y}" width="{wide}" height="{tall}" rx="8" class="{classes}" stroke-width="1.5"/>')
        c.text(name, x, y + tall / 2, "m", bold=True, size=13)

    def arrow(*points):
        """Along the points, with round corners and a head at the end."""
        path = f"M{num(points[0][0])} {num(points[0][1])}"
        for (x0, y0), (x, y), (x1, y1) in zip(points, points[1:], points[2:]):
            before, after = math.dist((x0, y0), (x, y)) / 8, math.dist((x1, y1), (x, y)) / 8
            path += f"L{num(x + (x0 - x) / before)} {num(y + (y0 - y) / before)}Q{num(x)} {num(y)} {num(x + (x1 - x) / after)} {num(y + (y1 - y) / after)}"
        (x0, y0), (x, y) = points[-2:]
        dx, dy = (x - x0) / math.dist((x0, y0), (x, y)), (y - y0) / math.dist((x0, y0), (x, y))
        x, y = x - 3 * dx, y - 3 * dy
        c.path(f"{path}L{num(x - 8 * dx)} {num(y - 8 * dy)}", INK, 0.65, 1.5)
        head = [(x, y), (x - 8 * dx - 4 * dy, y - 8 * dy + 4 * dx), (x - 8 * dx + 4 * dy, y - 8 * dy - 4 * dx)]
        c.parts.append(f'<path d="{line(head)}z" class="{c.css("fill", INK, 0.65)}"/>')

    def between(one, two, there, back=()):
        """Arrows between neighbors in the top row, labeled above and below."""
        left, right, middle = at[one][0] + wide / 2, at[two][0] - wide / 2, (at[one][0] + at[two][0]) / 2
        y = top + tall / 2
        arrow((left + 3, y - 7 * bool(back)), (right, y - 7 * bool(back)))
        for i, text in enumerate(reversed(there)):
            c.text(text, middle, y - 7 * bool(back) - 13 - 15 * i, "m")
        if back:
            arrow((right - 3, y + 7), (left, y + 7))
        for i, text in enumerate(back):
            c.text(text, middle, y + 21 + 15 * i, "m")

    between("EMPTY", "ENTERING", ["something", "steps on"])
    between("ENTERING", "OCCUPIED", ["settles near a", "cat's weight"], ["partial step-off"])
    between("OCCUPIED", "ELIMINATING", ["holds still"], ["moves again"])
    x, bottom, side = at["GAP"][0], top + tall, low + tall / 2
    arrow((x - 16, bottom + 3), (x - 16, low))
    c.text("steps off", x - 26, (bottom + low) / 2, "e")
    arrow((x + 16, low - 3), (x + 16, bottom))
    c.text("weight returns", x + 26, (bottom + low) / 2)
    arrow((at["OCCUPIED"][0], bottom + 3), (at["OCCUPIED"][0], side), (x + wide / 2, side))
    c.text("steps off", (at["OCCUPIED"][0] + x + wide / 2) / 2, side - 12, "m")
    arrow((x - wide / 2 - 3, side), (at["EMPTY"][0], side), (at["EMPTY"][0], bottom))
    c.text("timeout", (at["EMPTY"][0] + x - wide / 2) / 2 + 4, side - 12, "m")
    c.save(
        "states.svg", low + tall + 2, "The state machine",
        "Empty becomes entering when something steps on, and occupied once the weight settles near a cat's. Occupied becomes eliminating "
        "while the cat holds still, and goes back when it moves, or to entering when it steps partly out. Stepping off leads from entering "
        "or occupied to gap. From there it is entering again if the weight returns, or empty when it stays off.",
    )  # fmt: skip


def visit(name, data, title, description):
    c, length = Chart(), data["length"]
    top, tall, low, short = 40, 120, 196, 150  # The weight, and the standard deviation below it
    height = low + short + 40
    most = 8 if data["stored"] > 5.5 else 6

    def x(sample):
        return LEFT + SPAN * sample / length

    def kg(grams):
        return top + tall * (1 - grams / 1000 / most)

    def deviation(grams):
        """Logarithmic: digging is a hundred times stronger than what tells pee from poop."""
        return low + short * (1 - (math.log10(max(grams, 0.4)) - math.log10(0.4)) / (3 - math.log10(0.4)))

    eliminations = [(a, b) for phase, a, b in data["phases"] if phase == "eliminating"]
    for a, b in eliminations:
        c.rect(x(a), top, x(b) - x(a), low + short - top, TEAL, 0.14, 0.26)

    # Phases
    labels = []
    for phase, a, b in data["phases"]:
        chosen, text = phase == "eliminating", phase.capitalize()
        c.rect(x(a) + 0.5, top - 10, max(x(b) - x(a) - 1, 1.5), 4, TEAL if chosen else INK, 1 if chosen else 0.4)
        labels.append([text, chosen, (x(a) + x(b)) / 2, (x(a) + x(b)) / 2, c.width(text, chosen) / 2])
    for _ in range(500):
        for one, two in zip(labels, labels[1:]):
            over = one[3] + one[4] + 9 - (two[3] - two[4])
            if over > 0:
                one[3], two[3] = one[3] - over / 2, two[3] + over / 2
        for label in labels:
            label[3] = min(max(label[3], label[4]), WIDTH - label[4])
    for text, chosen, at, middle, _ in labels:
        c.text(text, middle, 9, "m", chosen)
        c.path(f"M{num(middle)} 18L{num(at)} {top - 12}", INK, 0.4)

    # Weight
    for tick in range(0, most + 1, 2):
        c.path(f"M{LEFT} {num(kg(tick * 1000))}h{SPAN}", INK, 0.12)
        c.text(f"{tick} kg" if tick else "0", LEFT - 8, kg(tick * 1000), "e", opacity=0.75)
    c.path(line([(x(i), min(max(kg(g), top - 4), top + tall + 4)) for i, g in data["weight"]]), BLUE, width=1.2)
    c.text("Weight", LEFT + SPAN + 10, kg(data["stored"] * 1000), bold=True)

    # Standard deviation
    for tick in (1, 10, 100, 1000):
        c.path(f"M{LEFT} {num(deviation(tick))}h{SPAN}", INK, 0.12)
        c.text(f"{tick} g" if tick < 1000 else "1 kg", LEFT - 8, deviation(tick), "e", opacity=0.75)
    c.text("Std dev", LEFT + SPAN + 10, deviation(300), bold=True)
    c.text("1 s windows", LEFT + SPAN + 10, deviation(300) + 15, opacity=0.75)
    for limit, text in ((STILL, "16 g: stillness"), (THRESHOLD, f"{THRESHOLD} g: threshold")):
        c.path(f"M{LEFT} {num(deviation(limit))}h{SPAN}", INK, 0.65, extra=' stroke-dasharray="4 4"')
        c.text(text, LEFT + SPAN + 6, deviation(limit), size=11.5)
    points = data["deviation"]
    c.path(line([(x(i), deviation(g)) for i, g in points]), INK, 0.55, 1.2)
    for (a, b), typical in zip(eliminations, data["medians"], strict=True):
        kind = "urination" if typical < THRESHOLD else "defecation"
        c.path(line([(x(i), deviation(g)) for i, g in points if a + 10 <= i < b - 10]), KINDS[kind], width=2.2)
        result, value = {"urination": "Urination", "defecation": "Defecation"}[kind], f"median {typical:.1f} g"
        right = x(b) + 8
        c.text(result, right, deviation(1.55), bold=True)
        c.text(value, right, deviation(1.55) + 15)

    # Time
    step = 600 if length > 3000 else 300
    for tick in range(0, length, step):
        c.text(f"{tick // 600}:{tick // 10 % 60:02d}", x(tick), low + short + 14, "m", opacity=0.75)
    c.text("minutes", LEFT + SPAN + 10, low + short + 14, opacity=0.75)
    c.save(f"visit-{name}.svg", height - 10, title, description)


def histogram(data):
    c = Chart()
    top, tall, left, span, high = 14, 230, 40, WIDTH - 56, 350
    base = top + tall

    def x(grams):
        return left + span * grams / 11

    for tick in range(0, high + 1, 50):
        c.path(f"M{left} {num(base - tall * tick / high)}h{span}", INK, 0.12 if tick else 0.4)
        c.text(str(tick), left - 8, base - tall * tick / high, "e", opacity=0.75)
    for tick in range(12):
        c.text(f"{tick}", x(tick), base + 14, "m", opacity=0.75)
    for kind, bins in data.items():
        for i, count in enumerate(bins):
            if count:
                h, r = tall * count / high, min(2.5, tall * count / high)
                path = f"M{num(x(i / 4) + 1)} {num(base)}v{num(r - h)}q0-{num(r)} {num(r)}-{num(r)}h{num(span / 44 - 2 - 2 * r)}q{num(r)} 0 {num(r)} {num(r)}v{num(h - r)}z"
                c.parts.append(f'<path d="{path}" class="{c.css("fill", KINDS[kind])}"/>')
    c.path(f"M{num(x(THRESHOLD))} {top - 10}V{base}", INK, 0.8, 1.5, ' stroke-dasharray="5 4"')
    c.text(f"{THRESHOLD} g threshold", x(THRESHOLD) + 8, top, bold=True)
    for kind, grams, count in (("urination", 1.85, 215), ("defecation", 5.9, 62)):
        y = base - tall * count / high
        c.rect(x(grams), y - 5, 10, 10, KINDS[kind])
        c.text(kind.capitalize(), x(grams) + 16, y, bold=True, size=13)
        c.text(f"{sum(data[kind])} visits", x(grams) + 16, y + 16)
    c.text("Elimination std dev (g)", left + span / 2, base + 36, "m")
    c.save(
        "std-dev.svg", base + 48, "Standard deviation of urinations and defecations",
        "Histogram of recorded visits by the median standard deviation during the elimination. Urinations gather between 0.9 and 2.1 grams, "
        "defecations between 4.2 and 9.2 grams, on either side of the 4 gram threshold.",
    )  # fmt: skip


def wobble(visits):
    """The same cat on a healthy scale and with litter under it, on one scale."""
    c = Chart()
    tall, low, high = 126, 3600, 5400
    longest = max(v["length"] for v in visits.values())
    for i, (title, value, v) in enumerate((("Healthy scale", TEAL, visits["healthy"]), ("Litter stuck under the board", BAD, visits["debris"]))):
        top = 30 + i * (tall + 58)

        def x(sample):
            return LEFT + SPAN * sample / longest

        def y(grams):
            return top + tall * (1 - (min(max(grams, low), high) - low) / (high - low))

        c.text(title, LEFT, top - 16, bold=True, size=13)
        for tick in (4000, 4500, 5000):
            c.path(f"M{LEFT} {num(y(tick))}h{SPAN}", INK, 0.12)
            c.text(f"{tick / 1000:.1f} kg", LEFT - 8, y(tick), "e", opacity=0.75)
        runs = [[]]  # Without what is off the chart
        for i, g in v["weight"]:
            runs[-1].append((x(i), y(g)))
            if not low < g < high and len(runs[-1]) > 1:
                runs.append([(x(i), y(g))])
            elif not low < g < high:
                runs[-1] = [(x(i), y(g))]
        c.path("".join(line(run) for run in runs if any(at < top + tall for _, at in run)), BLUE, 0.55, 1)
        bottom, above = v["band"]
        a, b = x(v["average"][0][0] - 50), x(v["average"][-1][0] + 50)
        c.rect(a, y(above), b - a, max(y(bottom) - y(above), 1), value, 0.2, 0.3)
        c.path(line([(x(i), y(g)) for i, g in v["average"]]), value, width=2.4)
        side = LEFT + SPAN + 4
        c.path(f"M{side} {num(y(above))}h5V{num(y(bottom))}h-5", value, width=1.5)
        c.text(f"{v['wobble']} g", side + 12, y((above + bottom) / 2) - 7, bold=True, size=13)
        c.text("Scale Wobble", side + 12, y((above + bottom) / 2) + 8, size=11.5)
        for tick in range(0, v["length"], 600):
            c.text(f"{tick // 600}:00", x(tick), top + tall + 12, "m", opacity=0.75)
    c.text("minutes", LEFT + SPAN + 10, top + tall + 12, opacity=0.75)
    x0 = LEFT + SPAN - 226
    for text, value, opacity, width in (("Weight", BLUE, 0.7, 1.5), ("10 s average", INK, 0.8, 2.4)):
        c.path(f"M{x0} 14h18", value, opacity, width)
        c.text(text, x0 + 24, 14)
        x0 += 96
    c.save(
        "wobble.svg", top + tall + 22, "Scale Wobble on a healthy and a faulty scale",
        f"Two visits by the same cat. On a healthy scale the 10 second average stays within {visits['healthy']['wobble']} grams while the cat digs. "
        f"With litter stuck under the board it wanders over {visits['debris']['wobble']} grams.",
    )  # fmt: skip


def stability(visits):
    """Scale Wobble of every visit in a week, and the doubt it adds up to."""
    c = Chart()
    top, tall, low, short, high, full = 36, 130, 190, 64, 620, 8
    step = SPAN / len(visits)

    def y(grams):
        return top + tall * (1 - min(grams, high) / high)

    problem = [i for i, v in enumerate(visits) if v["doubt"] == full]
    a, b = LEFT + step * problem[0], LEFT + step * (problem[-1] + 1)
    c.rect(a, top, b - a, low + short - top, BAD, 0.1, 0.16)
    c.text("Base Stability: problem", (a + b) / 2, top - 14, "m", bold=True)
    c.rect(a, top - 4, b - a, 4, BAD)
    for tick in (0, 200, 400, 600):
        c.path(f"M{LEFT} {num(y(tick))}h{SPAN}", INK, 0.12 if tick else 0.4)
        c.text(f"{tick} g" if tick else "0", LEFT - 8, y(tick), "e", opacity=0.75)
    c.path(f"M{LEFT} {num(y(100))}h{SPAN}", INK, 0.65, extra=' stroke-dasharray="4 4"')
    c.text("100 g: wobbly", LEFT + SPAN + 6, y(100), size=11.5)
    c.text("Scale Wobble", LEFT + SPAN + 6, y(400), bold=True)
    c.text("per visit", LEFT + SPAN + 6, y(400) + 15, opacity=0.75)
    unit = short / full
    for i, v in enumerate(visits):
        left, value = LEFT + step * i + 4, BAD if v["wobble"] > 100 else TEAL
        c.rect(left, y(v["wobble"]), step - 8, top + tall - y(v["wobble"]), value)
        for k in range(full):
            on = k < v["doubt"]
            c.rect(left, low + short - unit * (k + 1) + 1.5, step - 8, unit - 1.5, BAD if on else INK, 1 if on else 0.08)
    c.text("8", LEFT - 8, low + unit / 2, "e", opacity=0.75)
    c.text("0", LEFT - 8, low + short, "e", opacity=0.75)
    c.text("Doubt", LEFT + SPAN + 6, low + short / 2 - 7, bold=True)
    c.text("after the visit", LEFT + SPAN + 6, low + short / 2 + 8, opacity=0.75)
    for day in sorted({v["day"] for v in visits}):
        its = [i for i, v in enumerate(visits) if v["day"] == day]
        a, b = LEFT + step * its[0], LEFT + step * (its[-1] + 1)
        c.path(f"M{num(a + 3)} {low + short + 9}H{num(b - 3)}", INK, 0.4)
        c.text(f"Day {day + 1}" if len(its) > 1 else f"{day + 1}", (a + b) / 2, low + short + 21, "m", opacity=0.75)
    wobbly = [v["wobble"] for v in visits if v["wobble"] > 100]
    c.save(
        "base-stability.svg", low + short + 32, "Base Stability over a week",
        f"Scale Wobble of {len(visits)} visits. {len(wobbly)} wobbly ones in a row, up to {max(wobbly)} grams, come with litter under the board. The second fills the "
        "doubt meter and Base Stability reports a problem, until two clean visits in a row empty it.",
    )  # fmt: skip


def change(pieces):
    """A litter change on the absolute weight. The pauses between the recordings are cut."""
    c = Chart()
    top, tall, gap, low, high = 54, 236, 16, -4500, 7500
    scale = (SPAN - gap * (len(pieces) - 1)) / sum(p["length"] for p in pieces)

    def y(grams):
        return top + tall * (1 - (min(max(grams, low), high) - low) / (high - low))

    colors = {"normal": (INK, 0.4), "off": (INK, 0.85), "lifted": (KINDS["urination"], 1), "empty": (TEAL, 1)}
    for tick in (-4000, -2000, 0, 2000, 4000, 6000):
        c.text(f"{tick // 1000} kg".replace("-", "\u2212") if tick else "0", LEFT - 8, y(tick), "e", opacity=0.75)
    left = LEFT
    steps = [["Old litter out,", "box off"], ["Board", "wiped"], ["Empty box", "back on"], ["Two bags of litter"]]
    for p, step in zip(pieces, steps, strict=True):
        wide = p["length"] * scale

        def x(sample):
            return left + sample * scale

        for tick in (-4000, -2000, 0, 2000, 4000, 6000):
            c.path(f"M{num(left)} {num(y(tick))}h{num(wide)}", INK, 0.12 if tick else 0.4)
        for grams in (-1000, 1350):
            c.path(f"M{num(left)} {num(y(grams))}h{num(wide)}", INK, 0.65, extra=' stroke-dasharray="4 4"')
        for i, text in enumerate(step):
            c.text(text, left + wide / 2, 24 - 15 * (len(step) - 1 - i), "m", bold=True)
        ends = [s[1] for s in p["states"][1:]] + [p["length"]]
        for (state, a), b in zip(p["states"], ends):
            c.rect(x(a) + 0.5, top - 14, (b - a) * scale - 1, 5, *colors[state])
        c.path(line([(x(i), y(g)) for i, g in p["weight"]]), BLUE, width=1.2)
        for a, b, mean in p["plateaus"]:
            c.path(f"M{num(x(a))} {num(y(mean))}H{num(x(b))}", BLUE, width=4, extra=' stroke-linecap="round"')
        c.text(p["clock"], left, top + tall + 14, opacity=0.75)
        left += wide + gap
    c.text("deep_clean", left - gap - wide - gap - 2, y(-2900), "e", bold=True)
    c.text("top_up", left - gap - 4, y(6400) + 18, "e", bold=True)
    c.text("4,965 g, inert for 30 s", left - gap - 4, y(6400) + 33, "e")
    side = LEFT + SPAN + 6
    c.text("\u22121 kg: lifted", side, y(-1000), size=11.5)
    c.text("0 g: box off", side, y(0), size=11.5)
    c.text("Empty Box Weight"[:9], side, y(1350) - 7, size=11.5)
    c.text("Weight", side, y(1350) + 7, size=11.5)
    legend = LEFT
    for state in ("normal", "lifted", "off", "empty"):
        c.rect(legend, top + tall + 32, 12, 5, *colors[state])
        c.text(state, legend + 17, top + tall + 34.5)
        legend += 34 + c.width(state)
    legend += 24
    c.path(f"M{num(legend)} {top + tall + 34.5}h16", BLUE, width=4, extra=' stroke-linecap="round"')
    c.text("plateau", legend + 24, top + tall + 34.5)
    c.save(
        "litter-change.svg", top + tall + 46, "A litter change as the tracker sees it",
        "The absolute weight falls to zero when the box comes off, far below zero while the board is lifted to be wiped, rises to the empty box "
        "weight, and then in steps by 4,965 grams as two bags of litter are poured in.",
    )  # fmt: skip


states()
box = json.loads((HERE / "box.json").read_text())
wobble(box["wobble"])
stability(box["visits"])
change(box["change"])
data = json.loads((HERE / "data.json").read_text())
for name, title in (("urination", "A visit with a urination"), ("defecation", "A visit with a defecation"), ("both", "A visit with both")):
    recorded = data["visits"][name]
    medians = " and ".join(f"{m:.1f} grams" for m in recorded["medians"])
    visit(name, recorded, title, f"The weight on the scale and its standard deviation in each second, with the phases of the visit. The median standard deviation while eliminating is {medians}.")
histogram(data["histogram"])
