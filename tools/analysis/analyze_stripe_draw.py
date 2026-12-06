import argparse
import csv
from collections import Counter
from pathlib import Path

from PIL import Image

from analyze_scanout import hashes, read_trace


p = argparse.ArgumentParser(description="Correlate a scanout stripe sample with captured draws.")
p.add_argument("case", type=Path, help="directory with scanout-rows.csv, stripe-draw.csv and frames/")
case = p.parse_args().case
trace = read_trace(case / 'scanout-rows.csv')
events = list(csv.reader((case / 'stripe-draw.csv').open()))
by_display = {}
for line, rows in trace:
    by_display.setdefault(rows[:, 0].tobytes(), []).append(line)

has_new_view = False
stale = {}
clean = {}
for path in sorted((case / 'frames').glob('*.png')):
    with Image.open(path) as image:
        if image.size != (640, 480):
            continue
        image = image.convert('RGB')
        color = image.getpixel((32, 155))
        if color[2] > 120 and color[2] > color[1] + 10:
            has_new_view = True
            records = clean
        elif has_new_view:
            records = stale
        else:
            continue
        for frame, base, _, _ in by_display.get(hashes(image).tobytes(), []):
            records[int(frame)] = (base, color, path.name)

print('stale sample and clean sample, by page', Counter(v[0] for v in stale.values()),
      Counter(v[0] for v in clean.values()))
print('distinct draw events', len(events))
for cases in (stale, clean):
    seen = set()
    for frame, (base, rgb, path) in sorted(cases.items()):
        if (base, path) in seen:
            continue
        seen.add((base, path))
        if len(seen) > 9:
            break
        print('trace frame', frame, 'page', base, 'RGB', rgb, 'PNG', path)
        prior = [row for row in events if row[2] == base and frame - 7 <= int(row[0]) <= frame + 1]
        for row in prior[-10:]:
            print('  ', ','.join(row))
