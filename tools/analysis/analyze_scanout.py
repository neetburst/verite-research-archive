import argparse
import re
from collections import Counter
from pathlib import Path

import numpy as np
from PIL import Image


def hashes(image):
    p = np.asarray(image.convert('RGB'), dtype=np.uint32)
    colors = (p[:, :, 0] << 16) | (p[:, :, 1] << 8) | p[:, :, 2]
    h = np.full(colors.shape[0], 2166136261, dtype=np.uint32)
    for column in colors.T:
        h = (h ^ column) * np.uint32(16777619)
    return h


def read_trace(path):
    frames = []
    with path.open() as trace:
        while header := trace.readline():
            fields = re.fullmatch(
                r'# (\d+) visible_base=([\da-f]+) next_base=([\da-f]+) visible_base_changes=(\d+)\n',
                header,
            )
            cols = np.array([[
                int(h, 16) for h in trace.readline().strip().split(',')[1:]
            ] for _ in range(480)], dtype=np.uint32)
            frames.append((fields.group(1, 2, 3, 4), cols))
    return frames


def summarize(case, bad_reference):
    trace = read_trace(case / 'scanout-rows.csv')
    images = []
    for path in sorted((case / 'frames').glob('*.png')):
        with Image.open(path) as image:
            if image.size == (640, 480):
                images.append((path, hashes(image)))
    images_by_hash = {h.tobytes(): p for p, h in images}
    print(case.name, len(trace), 'traced frames,', len(images), 'captured frames')
    print('visible page transitions inside a frame:', sum(int(meta[3]) for meta, _ in trace))
    band = slice(133, 230)
    ranked = sorted(trace, key=lambda x: -int(np.count_nonzero(x[1][band, 0] == bad_reference[band])))
    for meta, rows in ranked[:5]:
        h = rows[:, 0]
        print(meta, 'PNG', images_by_hash.get(h.tobytes(), ''),
              'band matches known split:', np.count_nonzero(h[band] == bad_reference[band]),
              'displayed vs VRAM at start/end:', np.count_nonzero(h == rows[:, 1]),
              np.count_nonzero(h == rows[:, 2]),
              'start/end band:', np.count_nonzero(h[band] == rows[band, 1]),
              np.count_nonzero(h[band] == rows[band, 2]))
    print('Unique page/stripe pairs:', len({(m[1], r[band, 0].tobytes()) for m, r in trace}))
    print('Repeated full stripe by page:', [(m, n) for (m, _), n in
                                           Counter((m[1], r[band, 0].tobytes()) for m, r in trace)
                                           .most_common(8)])
    if images:
        for path, h in images[:3]:
            print('early capture', path.name, np.count_nonzero(h[band] == bad_reference[band]))
        for selected in (0, 5, 15, 22, 30, 40, 60, 95, 160, 240):
            if selected >= len(images):
                break
            path, h = images[selected]
            tests = [(meta, rows) for meta, rows in trace if np.array_equal(rows[:, 0], h)]
            same_band = [(meta, rows) for meta, rows in trace if np.array_equal(rows[band, 0], h[band])]
            print('recorded', selected, path.name, 'band repetitions', len(same_band),
                  'page counts', Counter(meta[1] for meta, _ in same_band),
                  'raw match start/end', [
                      (meta[0], np.count_nonzero(h == rows[:, 1]), np.count_nonzero(h == rows[:, 2]),
                       np.count_nonzero(h[band] == rows[band, 1]), np.count_nonzero(h[band] == rows[band, 2]))
                      for meta, rows in tests[:1]
                  ])
            if selected == 240:
                print('band vs earlier 2D frames', max(np.count_nonzero(h[band] == old[band]) for _, old in images[:24]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description="Compare captured display and traced VRAM scanline hashes.")
    parser.add_argument("reference", type=Path, help="known affected 640x480 reference frame")
    parser.add_argument("cases", nargs="+", type=Path, help="directories with scanout-rows.csv and frames/")
    args = parser.parse_args()
    with Image.open(args.reference) as image:
        if image.size != (640, 480):
            parser.error("reference frame must be 640x480")
        bad_reference = hashes(image)

    for case in args.cases:
        summarize(case, bad_reference)
