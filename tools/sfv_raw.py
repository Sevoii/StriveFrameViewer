#!/usr/bin/env python3
"""
Decode and search StriveFrameViewer raw captures (raw_<time>.bin, written by the F10 recorder) next to their
dump_<time>.csv, to find game fields that are not mapped yet (health, tension, burst, RISC, combo counter, timer).

Usage:
  python sfv_raw.py RAW.bin summary [--region p2_player] [--min-changes 2] [--max-changes 400]
  python sfv_raw.py RAW.bin track REGION OFFSET [--rows A-B]
  python sfv_raw.py RAW.bin changed-at ROW [--region R] [--window 2] [--quiet 30]
  python sfv_raw.py RAW.bin damage            # candidates for health, from hitstun/blockstun starts in the CSV
  python sfv_raw.py RAW.bin event STATE_SUBSTRING [--player p1]   # offsets that change when a state starts

Values are shown as signed 32-bit ints. Offsets are hex byte offsets into the region (e.g. asw_player).
"""
import argparse
import csv
import struct
import sys
from collections import defaultdict
from pathlib import Path

RECORD_MAGIC = 0x52465246


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


class Capture:
    def __init__(self, path):
        self.path = Path(path)
        data = self.path.read_bytes()
        if data[:8] != b"SFVRAW1\0":
            sys.exit(f"{path}: not a StriveFrameViewer raw capture")
        pos = 8
        (count,) = struct.unpack_from("<I", data, pos)
        pos += 4
        self.regions = {}  # id -> (name, size)
        for _ in range(count):
            rid, size = struct.unpack_from("<BI", data, pos)
            pos += 5
            name = data[pos:pos + 32].split(b"\0", 1)[0].decode()
            pos += 32
            self.regions[rid] = (name, size)
        self.region_ids = {name: rid for rid, (name, _) in self.regions.items()}

        # history[rid][offset] = [(row, value), ...] (value set at that row and kept until the next entry)
        self.history = {rid: defaultdict(list) for rid in self.regions}
        self.frames = []  # row -> game_frame
        self.unreadable = defaultdict(list)  # rid -> rows
        while pos + 12 <= len(data):
            magic, frame, row = struct.unpack_from("<IiI", data, pos)
            if magic != RECORD_MAGIC:
                print(f"warning: bad record magic at byte {pos}, stopping", file=sys.stderr)
                break
            pos += 12
            truncated = False
            for _ in range(len(self.regions)):
                if pos + 6 > len(data):
                    truncated = True
                    break
                rid, ok, n = struct.unpack_from("<BBI", data, pos)
                pos += 6
                if pos + n * 8 > len(data):
                    truncated = True
                    break
                if not ok:
                    self.unreadable[rid].append(row)
                hist = self.history[rid]
                for off, val in struct.iter_unpack("<II", data[pos:pos + n * 8]):
                    hist[off].append((row, val))
                pos += n * 8
            if truncated:
                break
            self.frames.append(frame)
        self.rows = len(self.frames)

        self.csv = []
        csv_path = self.path.with_name(self.path.name.replace("raw_", "dump_").replace(".bin", ".csv"))
        if csv_path.exists():
            with csv_path.open(newline="") as f:
                self.csv = list(csv.DictReader(f))

    def rid(self, name):
        if name not in self.region_ids:
            sys.exit(f"unknown region {name}; have {', '.join(self.region_ids)}")
        return self.region_ids[name]

    def series(self, rid, off):
        """Dense list of values per row (0 before the first entry, as the capture starts from zero)."""
        out = [0] * self.rows
        hist = self.history[rid].get(off, [])
        value, idx = 0, 0
        for row in range(self.rows):
            while idx < len(hist) and hist[idx][0] <= row:
                value = hist[idx][1]
                idx += 1
            out[row] = s32(value)
        return out

    def changes(self, rid, off):
        """[(row, before, after)] for every change after the first read (row 0)."""
        hist = self.history[rid].get(off, [])
        out, prev = [], 0
        for row, val in hist:
            if row > 0:
                out.append((row, s32(prev), s32(val)))
            prev = val
        return out

    def change_rows(self, rid, off):
        return [row for row, _, _ in self.changes(rid, off)]


def csv_starts(cap, column, predicate):
    """Rows where predicate(value) becomes true in the CSV column."""
    rows, prev = [], False
    for r in cap.csv:
        try:
            now = predicate(r[column])
        except (KeyError, ValueError):
            now = False
        if now and not prev:
            rows.append(int(r["row"]))
        prev = now
    return rows


def cmd_summary(cap, a):
    regions = [cap.rid(a.region)] if a.region else list(cap.regions)
    for rid in regions:
        name = cap.regions[rid][0]
        print(f"== {name}")
        rows = []
        for off, hist in cap.history[rid].items():
            changes = len(cap.change_rows(rid, off))
            if not (a.min_changes <= changes <= a.max_changes):
                continue
            vals = [s32(v) for _, v in hist]
            rows.append((off, changes, min(vals), max(vals), vals[0], vals[-1]))
        rows.sort()
        for off, ch, lo, hi, first, last in rows:
            print(f"  +0x{off:05X}  changes={ch:5d}  min={lo:11d}  max={hi:11d}  first={first:11d}  last={last:11d}")


def parse_rows(spec, total):
    if not spec:
        return 0, total - 1
    a, _, b = spec.partition("-")
    return int(a), int(b) if b else int(a)


def cmd_track(cap, a):
    rid = cap.rid(a.region)
    off = int(a.offset, 16)
    lo, hi = parse_rows(a.rows, cap.rows)
    last = None
    for row, v in enumerate(cap.series(rid, off)):
        if lo <= row <= hi and v != last:
            extra = ""
            if cap.csv and row < len(cap.csv):
                r = cap.csv[row]
                extra = f"  p1={r['p1_state']:<16} p2={r['p2_state']:<16}"
            print(f"row {row:6d} frame {cap.frames[row]:7d}  {v:11d}{extra}")
            last = v


def cmd_changed_at(cap, a):
    """Offsets that change within +-window of ROW but were quiet for `quiet` rows before it."""
    target = a.row
    regions = [cap.rid(a.region)] if a.region else list(cap.regions)
    for rid in regions:
        hits = []
        for off in cap.history[rid]:
            ch = cap.change_rows(rid, off)
            near = [r for r in ch if abs(r - target) <= a.window]
            before = [r for r in ch if target - a.window - a.quiet <= r < target - a.window]
            if near and not before:
                series = cap.series(rid, off)
                b = series[max(0, target - a.window - 1)]
                after = series[min(cap.rows - 1, target + a.window)]
                hits.append((off, b, after))
        print(f"== {cap.regions[rid][0]}: {len(hits)} offsets")
        for off, b, after in sorted(hits):
            print(f"  +0x{off:05X}  {b:11d} -> {after:11d}  (delta {after - b:+d})")


def score_event(cap, rid, starts, window, want=None):
    """For each offset: how many event starts have a (wanted) change within [start-1, start+window], and how many
    of its changes are unrelated to any start."""
    import bisect
    starts = sorted(starts)
    results = []
    for off in cap.history[rid]:
        ch = cap.changes(rid, off)
        if not ch or len(ch) > 50 * max(1, len(starts)):
            continue
        matched_starts, unrelated = set(), 0
        for row, before, after in ch:
            i = bisect.bisect_left(starts, row - window)
            hit = False
            while i < len(starts) and starts[i] <= row + 1:
                if starts[i] - 1 <= row <= starts[i] + window:
                    hit = True
                    if want is None or want(before, after):
                        matched_starts.add(starts[i])
                i += 1
            if not hit:
                unrelated += 1
        vals = [s32(v) for _, v in cap.history[rid][off]]
        m = len(matched_starts)
        results.append((m / len(starts), -unrelated, off, m, unrelated, min(vals), max(vals)))
    results.sort(reverse=True)
    return results


def cmd_damage(cap, a):
    if not cap.csv:
        sys.exit("needs the matching dump_*.csv next to the raw file")
    for side in ("p1", "p2"):
        starts = csv_starts(cap, f"{side}_hitstun", lambda v: int(v) > 0)
        rid = cap.rid(f"{side}_player")
        print(f"== {side}: {len(starts)} hitstun starts")
        if not starts:
            continue
        res = score_event(cap, rid, starts, a.window, want=lambda b, af: 0 <= af < b <= 100000)
        for frac, _, off, m, u, lo, hi in res[:a.top]:
            print(f"  +0x{off:05X}  decreased at {m}/{len(starts)} hits  other changes={u:4d}  range {lo}..{hi}")


def cmd_event(cap, a):
    if not cap.csv:
        sys.exit("needs the matching dump_*.csv next to the raw file")
    starts = csv_starts(cap, f"{a.player}_state", lambda v: a.state.lower() in v.lower())
    print(f"{len(starts)} starts of a {a.player} state containing '{a.state}': rows {starts[:20]}")
    if not starts:
        return
    regions = [cap.rid(a.region)] if a.region else list(cap.regions)
    for rid in regions:
        res = score_event(cap, rid, starts, a.window)
        print(f"== {cap.regions[rid][0]}")
        for frac, _, off, m, u, lo, hi in res[:a.top]:
            print(f"  +0x{off:05X}  changed at {m}/{len(starts)}  other changes={u:4d}  range {lo}..{hi}")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("raw")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("summary")
    s.add_argument("--region")
    s.add_argument("--min-changes", type=int, default=1)
    s.add_argument("--max-changes", type=int, default=10**9)
    s = sub.add_parser("track")
    s.add_argument("region")
    s.add_argument("offset")
    s.add_argument("--rows")
    s = sub.add_parser("changed-at")
    s.add_argument("row", type=int)
    s.add_argument("--region")
    s.add_argument("--window", type=int, default=2)
    s.add_argument("--quiet", type=int, default=30)
    s = sub.add_parser("damage")
    s.add_argument("--window", type=int, default=3)
    s.add_argument("--top", type=int, default=15)
    s = sub.add_parser("event")
    s.add_argument("state")
    s.add_argument("--player", default="p1")
    s.add_argument("--region")
    s.add_argument("--window", type=int, default=3)
    s.add_argument("--top", type=int, default=15)
    a = p.parse_args()

    cap = Capture(a.raw)
    print(f"{cap.rows} frames, regions: {', '.join(n for n, _ in cap.regions.values())}, csv rows: {len(cap.csv)}")
    {"summary": cmd_summary, "track": cmd_track, "changed-at": cmd_changed_at, "damage": cmd_damage, "event": cmd_event}[a.cmd](cap, a)


if __name__ == "__main__":
    main()
