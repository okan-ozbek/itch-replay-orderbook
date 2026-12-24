"""Draw update-count and percentile charts from itch_replay_latency CSV files."""

import argparse
import csv
import math
from pathlib import Path

BOOKS = {
    "map": ("Map", "#8DA5DF"),
    "sorted-vector": ("Sorted vector", "#E2A383"),
    "price-ladder": ("Price ladder", "#B195D4"),
    "indexed-ladder": ("Indexed ladder", "#6EB59F"),
    "indexed-ladder-dense": ("Indexed ladder (dense)", "#1C698D"),
}
PERCENTILES = {50: "P50", 99: "P99", 99.9: "P99.9", 99.99: "P99.99"}
BIN_NS = 20
COUNT_LIMIT_NS = 400
LEFT, TOP, RIGHT, BOTTOM = 85, 115, 866, 362


def label(x, y, value, size=14, anchor="start", weight=400):
    return (
        f'<text x="{x:.2f}" y="{y:.2f}" font-size="{size}" text-anchor="{anchor}" '
        f'font-weight="{weight}">{value}</text>'
    )


def start_chart(title, description, books):
    parts = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="900" height="430" viewBox="0 0 900 430" '
        'role="img" aria-labelledby="title description">',
        f'<title id="title">{title}</title>',
        f'<desc id="description">{description}</desc>',
        '<rect width="100%" height="100%" rx="8" fill="#ffffff"/>',
        '<g font-family="Arial, system-ui, sans-serif" fill="#172337">',
        label(34, 39, title, size=24, weight=700),
    ]
    for book, x in zip(books, (34, 184, 342, 493, 654)):
        name, color = BOOKS[book]
        parts.append(f'<path d="M {x} 69 h 19" stroke="{color}" stroke-width="4"/>')
        parts.append(label(x + 27, 74, name, size=13))
    return parts


def draw_axes(parts, ticks, position_y, y_label):
    parts.append(label(LEFT, TOP - 9, y_label, size=13))
    for tick in ticks:
        y = position_y(tick)
        parts.append(f'<path d="M {LEFT} {y:.2f} H {RIGHT}" stroke="#dde4ec"/>')
        parts.append(label(LEFT - 9, y + 4, f"{tick:,}", size=12, anchor="end"))
    parts.append(f'<path d="M {LEFT} {TOP} V {BOTTOM} H {RIGHT}" fill="none" stroke="#a5b1bf"/>')


def smooth_path(points):
    slopes = [(y1 - y0) / (x1 - x0) for (x0, y0), (x1, y1) in zip(points, points[1:])]
    # Keep each segment's control points within its endpoint range.
    tangents = [slopes[0]]
    for before, after in zip(slopes, slopes[1:]):
        magnitude = min(abs(before), abs(after))
        tangents.append(math.copysign(magnitude, before) if before * after > 0 else 0)
    tangents.append(slopes[-1])

    start_x, start_y = points[0]
    segments = [f"M {start_x:.2f} {start_y:.2f}"]
    for (x0, y0), (x1, y1), slope0, slope1 in zip(points, points[1:], tangents, tangents[1:]):
        handle = (x1 - x0) * 0.42
        segments.append(
            f"C {x0 + handle:.2f} {y0 + slope0 * handle:.2f} "
            f"{x1 - handle:.2f} {y1 - slope1 * handle:.2f} {x1:.2f} {y1:.2f}"
        )
    return " ".join(segments)


def draw_distribution(counts):
    def x(ns):
        return LEFT + (RIGHT - LEFT) * ns / COUNT_LIMIT_NS

    peak = max(1, *(max(series) for series in counts.values()))
    rough_step = max(1, peak / 4)
    decade = 10 ** math.floor(math.log10(rough_step))
    step = next(m * decade for m in (1, 2, 5, 10) if m * decade >= rough_step)
    ceiling = math.ceil(peak / step) * step

    def y(count):
        return BOTTOM - (BOTTOM - TOP) * count / ceiling

    parts = start_chart(
        "Order-update latency distribution",
        f"Measured updates per {BIN_NS} nanosecond band, from 0 to {COUNT_LIMIT_NS} nanoseconds. "
        "Dense order references are prepared before timing.",
        counts,
    )
    draw_axes(parts, range(0, ceiling + 1, step), y, f"Sampled updates per {BIN_NS} ns")
    for ns in range(0, COUNT_LIMIT_NS + 1, 50):
        parts.append(label(x(ns), BOTTOM + 21, str(ns), size=12, anchor="middle"))
    parts.append(label((LEFT + RIGHT) / 2, 409, "Latency per update (ns)", anchor="middle"))

    for book, series in counts.items():
        _, color = BOOKS[book]
        points = [(LEFT, y(series[0]))]
        points.extend((x((index + 0.5) * BIN_NS), y(count)) for index, count in enumerate(series))
        points.append((RIGHT, y(series[-1])))
        parts.append(f'<path d="{smooth_path(points)}" fill="none" stroke="{color}" '
                     'stroke-width="3.5" stroke-linecap="round" stroke-linejoin="round"/>')

    return "\n".join([*parts, "</g>", "</svg>", ""])


def draw_percentiles(percentiles):
    highest_percentile = max(PERCENTILES)
    largest = max(2, *(series[highest_percentile] for series in percentiles.values()))
    log_ceiling = math.log10(largest) + 0.18

    def y(ns):
        return BOTTOM - (BOTTOM - TOP) * math.log10(max(1, ns)) / log_ceiling

    parts = start_chart(
        "Order-update latency percentiles",
        "Grouped bars compare P50, P99, P99.9, and P99.99 on a logarithmic nanosecond scale. "
        "Dense order references are prepared before timing.",
        percentiles,
    )
    draw_axes(parts, (10 ** i for i in range(math.floor(log_ceiling) + 1)), y, "Latency (ns, log scale)")
    group_width = (RIGHT - LEFT) / len(PERCENTILES)
    bar_step = 30
    bar_width = 23

    for group, (percentile, heading) in enumerate(PERCENTILES.items()):
        center = LEFT + (group + 0.5) * group_width
        parts.append(label(center, BOTTOM + 27, heading, anchor="middle", weight=650))
        for index, (book, values) in enumerate(percentiles.items()):
            _, color = BOOKS[book]
            ns = values[percentile]
            x = center + (index - (len(percentiles) - 1) / 2) * bar_step
            top = y(ns)
            parts.append(
                f'<rect x="{x - bar_width / 2:.2f}" y="{top:.2f}" width="{bar_width}" '
                f'height="{max(1, BOTTOM - top):.2f}" fill="{color}"/>'
            )
            value = f"{ns:,.0f}" if ns < 10_000 else f"{ns / 1000:.1f}k"
            parts.append(label(x, top - 7, value, size=10, anchor="middle"))

    return "\n".join([*parts, "</g>", "</svg>", ""])


def read_csv(path):
    data = path.read_bytes()
    encoding = "utf-16" if data.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
    return csv.DictReader(data.decode(encoding).splitlines())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("percentiles", type=Path)
    parser.add_argument("counts", type=Path)
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()

    percentiles = {book: {} for book in BOOKS}
    for row in read_csv(args.percentiles):
        book = row["book"]
        if book in percentiles:
            percentiles[book][float(row["percentile"])] = float(row["ns"])

    percentiles = {book: values for book, values in percentiles.items() if values}
    counts = {book: [0] * (COUNT_LIMIT_NS // BIN_NS) for book in percentiles}
    for row in read_csv(args.counts):
        book = row["book"]
        ns = round(float(row["ns"]))
        if book in counts and 0 <= ns < COUNT_LIMIT_NS:
            counts[book][ns // BIN_NS] += int(row["count"])

    stem = args.percentiles.stem
    (args.output_dir / f"{stem}-distribution.svg").write_text(draw_distribution(counts), encoding="utf-8")
    (args.output_dir / f"{stem}-quantiles.svg").write_text(draw_percentiles(percentiles), encoding="utf-8")


if __name__ == "__main__":
    main()
