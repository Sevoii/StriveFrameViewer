"""Pull Guilty Gear Strive move data from Dustloop into the repo. Run once per game patch, then commit the result.

    python tools/update_dustloop.py

Reads Dustloop's move table through the wiki's Cargo API and writes
tools/companion/data/dustloop/MoveData_GGST.json, which ships with the companion app in every release. Prints what
changed since the last run (moves added, removed or changed, per character), so a patch's changes are visible before
you commit.

Polite by design: it checks Dustloop's robots.txt first and stops if automated access is disallowed, sends a
User-Agent naming this project, and waits between requests. Python 3.9+, standard library only.

Options:
    --table NAME   Cargo table (default MoveData_GGST; Dustloop lists them at Special:CargoTables)
    --api URL      the wiki's api.php (default https://www.dustloop.com/wiki/api.php)
    --dry-run      fetch and show the changes, but don't write the file
"""
import argparse
import json
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import urllib.robotparser
from datetime import datetime, timezone
from pathlib import Path

if sys.version_info < (3, 9):
    sys.exit("Needs Python 3.9 or newer.")

REPO = Path(__file__).resolve().parent.parent
OUT_DIR = REPO / "tools" / "companion" / "data" / "dustloop"
DEFAULT_API = "https://www.dustloop.com/wiki/api.php"
DEFAULT_TABLE = "MoveData_GGST"
USER_AGENT = "StriveSituationLibrary-move-data/1.0 (maintainer script, run once per game patch)"
PAGE = 500          # rows per request (the usual Cargo API limit)
PAUSE = 1.5         # seconds between requests
CHARA_KEYS = ("chara", "character", "Chara", "Character")
MOVE_KEYS = ("input", "Input", "name", "Name")


def fail(msg):
    sys.exit(f"update_dustloop: {msg}")


def get_json(url):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT, "Accept": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            data = json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        fail(f"{url}\n  HTTP {e.code} {e.reason}")
    except urllib.error.URLError as e:
        fail(f"couldn't reach {url}\n  {e.reason}")
    except ValueError:
        fail(f"{url} didn't return JSON. Is --api pointing at the wiki's api.php?")
    if isinstance(data, dict) and "error" in data:
        err = data["error"]
        raise ApiError(f"{err.get('code', '?')}: {err.get('info', err)}")
    time.sleep(PAUSE)
    return data


class ApiError(Exception):
    pass


def check_robots(api):
    parts = urllib.parse.urlsplit(api)
    robots_url = f"{parts.scheme}://{parts.netloc}/robots.txt"
    rp = urllib.robotparser.RobotFileParser()
    req = urllib.request.Request(robots_url, headers={"User-Agent": USER_AGENT})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            rp.parse(r.read().decode("utf-8", "replace").splitlines())
    except urllib.error.HTTPError as e:
        if e.code in (401, 403):
            fail(f"{robots_url} refused access (HTTP {e.code}), so automated access isn't allowed. Not fetching.")
        return  # no robots.txt: nothing disallowed
    except urllib.error.URLError as e:
        fail(f"couldn't reach {robots_url}\n  {e.reason}")
    probe = f"{api}?action=cargoquery"
    if not rp.can_fetch(USER_AGENT, probe):
        fail(f"{robots_url} disallows automated access to {parts.path} for this script. Not fetching.\n"
             "Ask Dustloop's editors whether there's a sanctioned export, or save the data by hand.")


def table_fields(api, table):
    url = f"{api}?{urllib.parse.urlencode({'action': 'cargofields', 'table': table, 'format': 'json'})}"
    try:
        data = get_json(url)
    except ApiError as e:
        fail(f"couldn't list the fields of {table} ({e}).\n"
             "Check the table name on Dustloop's Special:CargoTables page and pass it with --table.")
    fields = list((data.get("cargofields") or {}).keys())
    if not fields:
        fail(f"{table} has no fields, or doesn't exist. Check Special:CargoTables and pass --table.")
    return fields


def fetch_rows(api, table, fields):
    rows, offset = [], 0
    order_options = ["_pageName,_ID", "_pageName", None]
    while True:
        params = {"action": "cargoquery", "tables": table, "fields": ",".join(["_pageName=page"] + [f"{f}={f.lstrip('_')}" if f.startswith("_") else f for f in fields]),
                  "limit": PAGE, "offset": offset, "format": "json"}
        if order_options[0]:
            params["order_by"] = order_options[0]
        try:
            data = get_json(f"{api}?{urllib.parse.urlencode(params)}")
        except ApiError as e:
            if offset == 0 and len(order_options) > 1:
                order_options.pop(0)  # this wiki doesn't accept that ordering: try a simpler one
                continue
            fail(f"query failed at row {offset}: {e}")
        page = [item.get("title", item) for item in data.get("cargoquery", [])]
        rows.extend(page)
        print(f"  {len(rows)} rows", end="\r", flush=True)
        if len(page) < PAGE:
            break
        offset += PAGE
    print()
    return rows


def first_key(keys, options):
    return next((k for k in options if k in keys), None)


def group(rows, fields):
    chara_key = first_key(fields, CHARA_KEYS)
    move_key = first_key(fields, MOVE_KEYS)
    characters = {}
    seen = set()
    for row in rows:
        row = {k: ("" if v is None else v) for k, v in row.items()}
        sig = json.dumps(row, sort_keys=True)
        if sig in seen:
            continue  # pagination overlap
        seen.add(sig)
        chara = row.get(chara_key) or row.get("page") or "?"
        if isinstance(chara, str) and "/" in chara and not chara_key:
            chara = chara.split("/")[1]  # "GGST/Sol Badguy" page names
        characters.setdefault(chara, []).append(row)
    for moves in characters.values():
        moves.sort(key=lambda r: (str(r.get(move_key, "")), json.dumps(r, sort_keys=True)))
    return dict(sorted(characters.items())), chara_key, move_key


def move_id(row, move_key):
    """Input plus name: Dustloop can list several versions of a move under one input."""
    parts = [str(row.get(k)) for k in dict.fromkeys([move_key, "input", "name"]) if k and row.get(k)]
    return " / ".join(parts) or json.dumps(row, sort_keys=True)


def report_changes(old, new, move_key):
    old_chars, new_chars = old.get("characters", {}), new["characters"]
    lines = []
    for chara in sorted(set(old_chars) | set(new_chars)):
        before = {move_id(r, move_key): r for r in old_chars.get(chara, [])}
        after = {move_id(r, move_key): r for r in new_chars.get(chara, [])}
        added = sorted(set(after) - set(before))
        removed = sorted(set(before) - set(after))
        changed = []
        for m in sorted(set(before) & set(after)):
            diffs = [f"{k} {before[m].get(k, '')!r} -> {after[m].get(k, '')!r}"
                     for k in sorted(set(before[m]) | set(after[m])) if before[m].get(k) != after[m].get(k)]
            if diffs:
                changed.append(f"{m}: " + "; ".join(diffs))
        if not (added or removed or changed):
            continue
        lines.append(f"{chara}:")
        lines += [f"  + {m}" for m in added] + [f"  - {m}" for m in removed] + [f"  ~ {c}" for c in changed]
    return lines


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--table", default=DEFAULT_TABLE)
    ap.add_argument("--api", default=DEFAULT_API)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    print(f"Checking {args.api} robots.txt")
    check_robots(args.api)
    print(f"Reading the fields of {args.table}")
    fields = table_fields(args.api, args.table)
    print(f"Fetching {args.table} ({len(fields)} fields)")
    rows = fetch_rows(args.api, args.table, fields)
    if not rows:
        fail("the table came back empty. Not overwriting the existing file.")
    characters, chara_key, move_key = group(rows, fields)

    out = OUT_DIR / f"{args.table}.json"
    new = {
        "source": "Dustloop Wiki (https://www.dustloop.com/w/GGST). Move data by Dustloop's editors.",
        "table": args.table,
        "api": args.api,
        "fetched": datetime.now(timezone.utc).strftime("%Y-%m-%d"),
        "fields": fields,
        "character_field": chara_key,
        "move_field": move_key,
        "characters": characters,
    }
    old = {}
    if out.is_file():
        try:
            old = json.loads(out.read_text(encoding="utf-8"))
        except ValueError:
            pass

    print(f"{sum(len(m) for m in characters.values())} moves for {len(characters)} characters")
    changes = report_changes(old, new, move_key)
    if not old:
        print("First run: no earlier data to compare with.")
    elif changes:
        print(f"Changes since {old.get('fetched', 'the last run')}:")
        print("\n".join(changes))
    else:
        print(f"No move changes since {old.get('fetched', 'the last run')}.")

    if args.dry_run:
        print("Dry run: nothing written.")
        return
    if old and not changes:
        return  # keep the old file (and its date) so git shows no change
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(new, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Wrote {out.relative_to(REPO)}. Review the changes above, then commit it with the release.")


if __name__ == "__main__":
    main()
