"""Plot the local MoldUDP64 recovery benchmark CSV files used in the README."""

import argparse
import math
from pathlib import Path

from plot_latency import label, read_csv

COLORS = ("#6277A5", "#11776F")
PERCENTILES = (50, 95, 99)


def load_run(path):
    results = {}
    settings = set()
    for row in read_csv(path):
        settings.add(tuple(int(row[key]) for key in ("burst_packets", "queued_packets", "samples")))
        key = (int(row["request_window"]), row["storage"], row["metric"], int(row["percentile"]))
        value = float(row["value"])
        if key in results or not math.isfinite(value) or value < 0:
            raise ValueError(f"{path}: invalid or duplicate measurement {key}")
        results[key] = value
    if len(settings) != 1:
        raise ValueError(f"{path}: expected one burst, queue size, and sample count")
    (burst, queued, samples), = settings
    return burst, queued, samples, results


def workload_label(run):
    burst, queued, _, _ = run
    suffix = f" + {queued} queued" if queued else ""
    return f"{burst} dropped{suffix}"


def nice_step(peak):
    target = max(peak / 4, 1)
    decade = 10 ** math.floor(math.log10(target))
    return min((scale * decade for scale in (1, 2, 2.5, 5, 10)), key=lambda step: abs(step - target))


def draw_panel(parts, left, title, labels, series, axis_label, decimals):
    plot_left, plot_width = left + 99, 272
    top, bottom = 132, 294
    peak = max(value for values in series for value in values)
    step = nice_step(peak)
    tick_count = max(1, math.ceil(peak * 1.08 / step))
    maximum = step * tick_count
    group_height = (bottom - top) / len(labels)

    def x(value):
        return plot_left + plot_width * value / maximum

    parts.append(label(left, 116, title, size=16, weight=700))
    for index in range(tick_count + 1):
        tick = step * index
        tick_x = x(tick)
        parts.append(f'<path d="M {tick_x:.2f} {top} V {bottom}" stroke="#DFE6EF"/>')
        parts.append(label(tick_x, bottom + 19, f"{tick:,g}", size=12, anchor="middle"))
    parts.append(label(plot_left + plot_width / 2, 342, axis_label, size=13, anchor="middle"))

    for group, name in enumerate(labels):
        center = top + (group + 0.5) * group_height
        parts.append(label(plot_left - 10, center + 4, name, size=13, anchor="end", weight=600))
        for index, (color, values) in enumerate(zip(COLORS, series)):
            value = values[group]
            row_y = center + (-9 if index == 0 else 9)
            end = x(value)
            parts.append(
                f'<rect x="{plot_left}" y="{row_y - 6.5:.2f}" width="{end - plot_left:.2f}" '
                f'height="13" rx="2" fill="{color}"/>'
            )
            parts.append(label(end + 6, row_y + 4, f"{value:,.{decimals}f}", size=11, weight=600))


def draw_chart(title, subtitle, legend, description, panels):
    parts = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="900" height="360" viewBox="0 0 900 360" '
        'role="img" aria-labelledby="title description">',
        f'<title id="title">{title}</title>',
        f'<desc id="description">{description}</desc>',
        '<rect width="900" height="360" rx="8" fill="#ffffff"/>',
        '<g font-family="Arial, system-ui, sans-serif" fill="#172337">',
        label(32, 36, title, size=24, weight=700),
        label(32, 61, subtitle, size=13),
    ]
    for x, name, color in zip((32, 216), legend, COLORS):
        parts.append(f'<rect x="{x}" y="77" width="15" height="10" rx="2" fill="{color}"/>')
        parts.append(label(x + 22, 87, name, size=13, weight=600))
    for left, panel in zip((32, 464), panels):
        draw_panel(parts, left, *panel)
    return "\n".join([*parts, "</g>", "</svg>", ""])


def recovery_chart(short, loaded):
    panels = []
    for run in (short, loaded):
        _, _, samples, results = run
        values = [[results[window, "heap", "recovery_us", p] for p in PERCENTILES] for window in (1, 4)]
        panels.append((
            f"{workload_label(run)} · {samples:,} trials per window",
            tuple(f"p{p}" for p in PERCENTILES), values, "Recovery latency (µs)", 1,
        ))
    return draw_chart(
        "MoldUDP64 recovery by request window",
        "Local UDP loopback · Heap storage · Two packets reordered after each burst",
        ("1 request in flight", "4 requests in flight"),
        "Paired horizontal bars compare p50, p95, and p99 recovery latency for windows of one and four. "
        "The panels cover eight dropped packets and 64 dropped packets with 24 later packets queued.",
        panels,
    )


def storage_chart(run):
    _, _, samples, results = run
    panels = []
    for name, suffix, axis, decimals in (
        ("Heap allocations", "allocations", "Allocations per trial", 0),
        ("Time spent storing packets", "us", "Storage time per trial (µs)", 1),
    ):
        values = [
            [results[1, storage, f"{role}_store_{suffix}", 50] for role in ("sender", "receiver")]
            for storage in ("heap", "ring")
        ]
        panels.append((name, ("Sender cache", "Receiver queue"), values, axis, decimals))
    return draw_chart(
        "MoldUDP64 packet storage trade-off",
        f"{workload_label(run)} · 1 request in flight · Median of {samples:,} trials per mode",
        ("Heap-backed packets", "Preallocated ring"),
        "Paired horizontal bars compare median allocation count and packet storage time "
        "for the sender cache and receiver queue with heap and ring-backed payloads.",
        panels,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("eight_drop_csv", type=Path)
    parser.add_argument("loaded_csv", type=Path)
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()

    short = load_run(args.eight_drop_csv)
    loaded = load_run(args.loaded_csv)
    if short[:2] != (8, 0) or loaded[:2] != (64, 24):
        raise ValueError("Expected the eight-drop run and the 64-drop run with 24 queued packets")
    for name, chart in (
        ("mold-recovery-latency.svg", recovery_chart(short, loaded)),
        ("mold-recovery-storage.svg", storage_chart(loaded)),
    ):
        (args.output_dir / name).write_text(chart, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
