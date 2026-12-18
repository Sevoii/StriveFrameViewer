#!/usr/bin/env python3
"""Situation Library companion app: a local web app over the mod's library folder (build plan Phase 7).

Run:   python server.py [--library PATH] [--port 8765] [--no-browser]
Then:  http://127.0.0.1:8765  (opens by itself)

The mod and this app never talk to each other: both read and write the library folder
(<Win64>/StriveFrameViewer_library). Edits made here are picked up in game with F9 (scripts, end behaviour) or the next
time the L panel opens (names, decks). Python 3.9+, standard library only. Listens on 127.0.0.1 only.
"""
import argparse
import io
import json
import os
import re
import shutil
import sys
import threading
import time
import urllib.parse
import webbrowser
import zipfile
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from names import Names, is_move  # noqa: E402

if sys.version_info < (3, 9):
    sys.exit(f"The companion app needs Python 3.9 or newer (this is {sys.version.split()[0]}).")

VERSION = "0.1.0"  # keep in step with StriveFrameData/include/version.h

HERE = Path(__file__).resolve().parent
STATIC = HERE / "static"
CONFIG = HERE / "companion_config.json"
# In a release the app sits in Win64 next to the library; in the repo it doesn't, so fall back to the Steam default
NEXT_TO_GAME = HERE.parent / "StriveFrameViewer_library"
STEAM_LIBRARY = Path(r"C:\Program Files (x86)\Steam\steamapps\common\GUILTY GEAR STRIVE\RED\Binaries\Win64\StriveFrameViewer_library")

# Same table as the mod (situation.cpp charaName): folder names only, files store the ID
CHARA = ["Sol", "Ky", "May", "Axl", "Chipp", "Potemkin", "Faust", "Millia", "Zato", "Ramlethal",
         "Leo", "Nagoriyuki", "Giovanna", "Anji", "Ino", "Goldlewis", "Jack-O", "Happy Chaos", "Baiken", "Testament",
         "Bridget", "Sin", "Bedman", "Asuka", "Johnny", "Elphelt", "ABA", "Slayer", "Dizzy", "Venom",
         "Unika", "Lucy"]


def chara_folder(cid):
    if cid == 34:
        return "Ragna"
    if isinstance(cid, int) and 0 <= cid < len(CHARA):
        return CHARA[cid]
    return f"Chara{cid}"


# drill grading (StriveFrameData/include/grading.h): the app checks and edits conditions; the mod grades
STANCES = ("standing", "crouching", "air")
REP_EVENT_FILES = 20  # recent reps whose events feed the move pickers


def validate_success(success, mixup_names):
    """The same checks as grading::parse in the mod, so a bad condition is caught here rather than in game.
    Returns the cleaned list (known keys only, in a fixed order) or raises ApiError."""
    if success is None:
        return None
    if not isinstance(success, list):
        raise ApiError('"success" must be a list of conditions')
    option_names = {n for m in mixup_names or [] for n in m if n}
    names, out = [], []
    for i, c in enumerate(success, 1):
        def bad(what):
            raise ApiError(f"condition {i}: {what}")
        if not isinstance(c, dict):
            bad("must be an object")
        clean = {}
        if c.get("label"):
            clean["label"] = str(c["label"])[:120]
        event = str(c.get("event") or "")
        if not event:
            bad('needs an event (hit, blocked, whiff, ...)')
        clean["event"] = event
        attacker = c.get("attacker") or ""
        if attacker not in ("", "you", "opponent"):
            bad('"attacker" must be you or opponent')
        if attacker:
            clean["attacker"] = attacker
        if c.get("move"):
            clean["move"] = str(c["move"])[:60]
        actions = c.get("actions") or []
        if not isinstance(actions, list) or not all(isinstance(a, str) for a in actions):
            bad('"actions" must be a list of action names')
        if actions:
            clean["actions"] = actions
        stance = c.get("stance") or ""
        if stance and stance not in STANCES:
            bad('"stance" must be standing, crouching or air')
        if stance:
            clean["stance"] = stance
        if c.get("hit"):
            if not isinstance(c["hit"], int) or c["hit"] < 1:
                bad('"hit" must be a number from 1')
            clean["hit"] = c["hit"]
        if isinstance(c.get("counter"), bool):
            clean["counter"] = c["counter"]
        frm = c.get("from") or "takeover"
        if frm not in ("start", "takeover") and not re.fullmatch(r"mixup:[1-9][0-9]*", frm) and not frm.startswith("option:") and frm not in names:
            bad(f'"from": "{frm}" isn\'t start, takeover, mixup:N, option:NAME or the name of an earlier condition')
        if frm.startswith("option:") and frm[7:] not in option_names:
            bad(f"no mixup option is named {frm[7:]}")
        if frm != "takeover":
            clean["from"] = frm
        w = c.get("within")
        if w is not None:
            if not (isinstance(w, list) and len(w) == 2 and all(isinstance(x, int) and not isinstance(x, bool) for x in w)):
                bad('"within" must be [first, last]')
            if w[0] < 0 or w[1] < w[0]:
                bad('"within" needs 0 <= first <= last')
            clean["within"] = w
        if c.get("not"):
            clean["not"] = True
        when = c.get("when")
        if when is not None:
            if not isinstance(when, dict):
                bad('"when" must be an object')
            if isinstance(when.get("option"), str):
                if when["option"] not in option_names:
                    bad(f"no mixup option is named {when['option']}")
                clean["when"] = {"option": when["option"]}
            else:
                m, o = when.get("mixup", 1), when.get("option")
                if not isinstance(m, int) or not isinstance(o, int) or m < 1 or o < 1:
                    bad('"when" needs {"mixup": N, "option": M} (from 1) or {"option": "name"}')
                clean["when"] = {"mixup": m, "option": o}
        if c.get("name"):
            if clean.get("not"):
                bad("a \"not\" condition can't be named: it has no event to count from")
            clean["name"] = str(c["name"])
            names.append(clean["name"])
        out.append(clean)
    return out


# Schema 4 (17 Dec 2026): neutral situations, P1 / P2 as recorded, one script per character (situation.cpp). Older
# ones are converted by the mod when its library panel opens for their matchup.
SCHEMA = 4
SIDES = ("p1", "p2")
MOVEMENT = ("CmnActFDash", "CmnActBDash", "CmnActJumpPre", "CmnActAirFDash", "CmnActAirBDash", "CmnActBurst", "CmnActRomanCancel")
THEN_VALUES = ["idle", "block", "crouch_block", "dummy"]
MAX_IMPORT = 20 * 1024 * 1024


class ApiError(Exception):
    def __init__(self, message, status=HTTPStatus.BAD_REQUEST):
        super().__init__(message)
        self.status = status


class Library:
    def __init__(self, root: Path):
        self.root = root
        self.lock = threading.Lock()
        self.names = Names(folder_name=chara_folder)

    @property
    def situations(self):
        return self.root / "situations"

    @property
    def decks(self):
        return self.root / "decks"

    def folder(self, rel: str) -> Path:
        """A situation folder from its library-relative path ("Sol/Johnny/<folder>"), refusing anything outside."""
        if not rel or not re.fullmatch(r"[^/\\]+/[^/\\]+/[^/\\]+", rel):
            raise ApiError("bad situation path")
        path = (self.situations / rel).resolve()
        if self.situations.resolve() not in path.parents or not (path / "situation.json").is_file():
            raise ApiError("no such situation", HTTPStatus.NOT_FOUND)
        return path

    def rel(self, folder: Path) -> str:
        return folder.relative_to(self.situations).as_posix()

    # ---- reading ----

    def reps(self):
        """reps.jsonl grouped by situation path"""
        out = {}
        path = self.root / "reps.jsonl"
        if not path.is_file():
            return out
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                try:
                    r = json.loads(line)
                except ValueError:
                    continue
                out.setdefault(r.get("path", ""), []).append(r)
        return out

    def summary(self, folder: Path, reps):
        rel = self.rel(folder)
        a, b = rel.split("/")[:2]
        item = {"path": rel, "p1": a, "p2": b, "folder": folder.name, "matchup": " vs ".join(sorted((a, b)))}
        try:
            data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
        except (OSError, ValueError) as e:
            item.update(name=folder.name, error=f"situation.json unreadable: {e}")
            return item
        start = data.get("start", {})
        r = reps.get(rel, [])
        item.update(
            name=data.get("name", folder.name), notes=data.get("notes", ""), tags=data.get("tags", []),
            created=data.get("created", ""), schema=data.get("schema"), game_build=data.get("game_build", ""),
            lead_in=start.get("frames_before_tag", 0), length=data.get("length_frames", 0), source=data.get("source", {}),
            reps={"count": len(r), "drifts": sum(1 for x in r if x.get("drift_frame") is not None),
                  "last": r[-1]["time"] if r else None},
            passes=sum(1 for x in r[-20:] if x.get("result") == "pass"),
            graded_reps=sum(1 for x in r[-20:] if x.get("result") in ("pass", "fail")),
        )
        if data.get("schema") != SCHEMA:
            item["old"] = True
            item["error"] = ("Saved in the old format: open the library in game (L) with this matchup loaded and the mod "
                             "converts it." if data.get("schema") in (2, 3) else f"schema {data.get('schema')} can't be loaded (tag it again)")
            return item
        chars = data.get("characters", {})
        item["chars"] = {k: chars.get(k) for k in SIDES}
        item["p1"], item["p2"] = chara_folder(chars.get("p1")), chara_folder(chars.get("p2"))
        item["matchup"] = " vs ".join(sorted((item["p1"], item["p2"])))
        item["scripts"] = {}
        for k in SIDES:
            sc = (data.get("scripts") or {}).get(k) or {}
            text = ""
            if sc.get("file") and (folder / sc["file"]).is_file():
                text = (folder / sc["file"]).read_text(encoding="utf-8", errors="replace")
            item["scripts"][k] = {"file": sc.get("file", ""), "then": sc.get("then", "idle"),
                                  "mixups": bool(re.search(r"^\s*startmix\b", text, re.M))}
        item["mixups"] = any(v["mixups"] for v in item["scripts"].values())
        item["graded"] = {k: len(((data.get("practise") or {}).get(k) or {}).get("success") or []) for k in SIDES}
        return item

    def list(self):
        reps = self.reps()
        items = []
        if self.situations.is_dir():
            for you in sorted(self.situations.iterdir()):
                if not you.is_dir():
                    continue
                for opp in sorted(you.iterdir()):
                    if not opp.is_dir():
                        continue
                    for folder in sorted(opp.iterdir(), reverse=True):
                        if (folder / "situation.json").is_file():
                            items.append(self.summary(folder, reps))
        return items

    def detail(self, rel):
        folder = self.folder(rel)
        data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
        reps = self.reps().get(rel, [])
        summary = self.summary(folder, {rel: reps})
        if summary.get("old"):
            return {"summary": summary, "json": data, "scripts": {}, "context": [], "reps": reps[-50:], "actions": {}, "dustloop": {}}
        scripts = {}
        for k in SIDES:
            file = ((data.get("scripts") or {}).get(k) or {}).get("file")
            if file and (folder / file).is_file():
                scripts[k] = (folder / file).read_text(encoding="utf-8", errors="replace")
        # context.csv: each character's recorded action per frame, from the start frame (offset 0)
        context = []
        ctx = folder / "context.csv"
        if ctx.is_file():
            lines = ctx.read_text(encoding="utf-8", errors="replace").splitlines()
            if lines:
                head = lines[0].split(",")
                col = {name: i for i, name in enumerate(head)}
                for line in lines[1:]:
                    v = line.split(",")
                    if len(v) < len(head):
                        continue
                    try:
                        if int(v[col["offset"]]) < 0:
                            continue
                    except (KeyError, ValueError):
                        continue
                    context.append({k: v[col[f"{k}_state"]] if f"{k}_state" in col else "" for k in SIDES})
        # moves seen for each character (the recording, then recent reps' events), in notation, for the condition editor
        chars = data.get("characters", {})
        seen = {k: set() for k in SIDES}
        for row in context:
            for k in SIDES:
                seen[k].add(row[k])
        for r in reps[-REP_EVENT_FILES:]:
            you = r.get("as") if r.get("as") in SIDES else "p1"
            other = "p2" if you == "p1" else "p1"
            for e in self.rep_events(r.get("events", ""), quiet=True):
                if e.get("move") and e.get("side") in ("you", "opponent"):
                    seen[you if e["side"] == "you" else other].add(e["move"])
        actions = {k: self.names.table(chars.get(k), [a for a in seen[k] if is_move(a) or a in MOVEMENT]) for k in SIDES}
        return {"summary": summary, "json": data, "scripts": scripts, "context": context, "reps": reps[-50:],
                "actions": actions, "dustloop": {k: self.names.moves(chars.get(k)) for k in SIDES}}

    def rep_events(self, rel, quiet=False):
        """one rep's events file (reps/<file>.jsonl under the library)"""
        if not rel or not re.fullmatch(r"reps/[A-Za-z0-9_.-]+\.jsonl", rel):
            if quiet:
                return []
            raise ApiError("bad events file")
        path = self.root / rel
        if not path.is_file():
            if quiet:
                return []
            raise ApiError("no such events file", HTTPStatus.NOT_FOUND)
        out = []
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                try:
                    out.append(json.loads(line))
                except ValueError:
                    continue
        return out

    # ---- writing ----

    @staticmethod
    def write_json(path: Path, data):
        """Top-level keys one per line, values compact, like the mod writes them; written via a temp file."""
        lines = ["{"]
        keys = list(data.keys())
        for i, k in enumerate(keys):
            v = data[k]
            if isinstance(v, dict) and k in ("start",):
                inner = ",\n".join(f"    {json.dumps(kk)}: {json.dumps(vv, separators=(', ', ': '))}" for kk, vv in v.items())
                text = "{\n" + inner + "\n  }"
            else:
                text = json.dumps(v, separators=(", ", ": "), ensure_ascii=False)
            lines.append(f"  {json.dumps(k)}: {text}" + ("," if i + 1 < len(keys) else ""))
        lines.append("}")
        tmp = path.with_suffix(".tmp")
        tmp.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        os.replace(tmp, path)

    def update_meta(self, rel, body):
        folder = self.folder(rel)
        with self.lock:
            data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
            if "name" in body:
                name = str(body["name"]).strip()
                if not name:
                    raise ApiError("the name can't be empty")
                data["name"] = name[:120]
            if "notes" in body:
                data["notes"] = str(body["notes"])[:4000]
            if "tags" in body:
                tags = body["tags"] if isinstance(body["tags"], list) else []
                data["tags"] = sorted({str(t).strip().lower()[:40] for t in tags if str(t).strip()})
            if data.get("schema") != SCHEMA and ("cpu" in body or "practise" in body):
                raise ApiError("convert it first: open the library in game (L) with this matchup loaded")
            # per character as the CPU: what follows its script, and names for its mixup options
            for k, cpu in (body.get("cpu") or {}).items():
                if k not in SIDES or not isinstance(cpu, dict):
                    raise ApiError("cpu settings are per side: p1 or p2")
                sc = data.setdefault("scripts", {}).setdefault(k, {})
                if "then" in cpu:
                    if cpu["then"] not in THEN_VALUES:
                        raise ApiError(f"then must be one of {', '.join(THEN_VALUES)}")
                    sc["then"] = cpu["then"]
                if "mixup_names" in cpu:
                    mn = cpu["mixup_names"]
                    if not isinstance(mn, list) or not all(isinstance(m, list) for m in mn):
                        raise ApiError("mixup_names must be a list of lists of names")
                    mn = [[str(n).strip()[:40] for n in m] for m in mn]
                    for m in mn:
                        named = [n for n in m if n]
                        if len(named) != len(set(named)):
                            raise ApiError("two options of one mixup have the same name")
                    if any(any(m) for m in mn):
                        sc["mixup_names"] = mn
                    else:
                        sc.pop("mixup_names", None)
            # per character you practise as: the grading conditions (checked against the other script's mixup names)
            for k, pr in (body.get("practise") or {}).items():
                if k not in SIDES or not isinstance(pr, dict):
                    raise ApiError("practise settings are per side: p1 or p2")
                other = "p2" if k == "p1" else "p1"
                names = ((data.get("scripts") or {}).get(other) or {}).get("mixup_names")
                try:
                    success = validate_success(pr.get("success"), names)
                except ApiError as e:
                    raise ApiError(f"practising as {chara_folder(data['characters'][k])}: {e}")
                mine = data.setdefault("practise", {}).setdefault(k, {})
                if success:
                    mine["success"] = success
                else:
                    mine.pop("success", None)
                    if not mine:
                        data["practise"].pop(k)
                if not data["practise"]:
                    data.pop("practise")
            self.write_json(folder / "situation.json", data)
        return self.summary(folder, self.reps())

    def write_script(self, rel, key, text):
        folder = self.folder(rel)
        data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
        file = ((data.get("scripts") or {}).get(key) or {}).get("file") if key in SIDES else None
        if data.get("schema") != SCHEMA or not file:
            raise ApiError("unknown script (old-format situations are converted when the library opens in game)")
        if not re.fullmatch(r"[A-Za-z0-9_.-]+", file) or not (folder / file).is_file():
            raise ApiError("the script file is missing")
        if len(text) > 1_000_000:
            raise ApiError("script too long")
        with self.lock:
            tmp = folder / (file + ".tmp")
            tmp.write_text(text.replace("\r\n", "\n"), encoding="utf-8", newline="\n")
            os.replace(tmp, folder / file)
        return {"ok": True}

    def delete(self, rel):
        folder = self.folder(rel)
        dest = self.root / "_deleted" / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        if dest.exists():
            dest = dest.with_name(dest.name + f"_{int(time.time())}")
        with self.lock:
            shutil.move(str(folder), str(dest))
        return {"ok": True, "moved_to": str(dest)}

    # ---- decks ----

    def list_decks(self):
        out = []
        if self.decks.is_dir():
            for p in sorted(self.decks.glob("*.json")):
                try:
                    d = json.loads(p.read_text(encoding="utf-8"))
                except (OSError, ValueError):
                    continue
                out.append({"file": p.name, "name": d.get("name", p.stem), "situations": [str(s) for s in d.get("situations", [])]})
        return out

    def save_deck(self, body):
        name = str(body.get("name", "")).strip()
        if not name:
            raise ApiError("a deck needs a name")
        items = [str(s) for s in body.get("situations", []) if isinstance(s, str)]
        file = body.get("file") or (re.sub(r"[^A-Za-z0-9_-]+", "_", name).strip("_").lower() or "deck") + ".json"
        if not re.fullmatch(r"[A-Za-z0-9_-]+\.json", file):
            raise ApiError("bad deck file name")
        self.decks.mkdir(parents=True, exist_ok=True)
        if not body.get("file"):
            base, n = file[:-5], 2
            while (self.decks / file).exists():
                file = f"{base}_{n}.json"
                n += 1
        with self.lock:
            tmp = self.decks / (file + ".tmp")
            tmp.write_text(json.dumps({"name": name[:80], "situations": items}, indent=2) + "\n", encoding="utf-8")
            os.replace(tmp, self.decks / file)
        return {"file": file, "name": name, "situations": items}

    def delete_deck(self, file):
        if not re.fullmatch(r"[A-Za-z0-9_-]+\.json", file or ""):
            raise ApiError("bad deck file name")
        p = self.decks / file
        if p.is_file():
            p.unlink()
        return {"ok": True}

    # ---- sharing ----

    def export_zip(self, rel):
        folder = self.folder(rel)
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            for p in sorted(folder.iterdir()):
                if p.is_file() and not p.name.endswith(".tmp"):
                    z.write(p, f"{folder.name}/{p.name}")
        return buf.getvalue(), folder.name + ".zip"

    def import_zip(self, raw: bytes):
        if len(raw) > MAX_IMPORT:
            raise ApiError("zip too large")
        try:
            z = zipfile.ZipFile(io.BytesIO(raw))
        except zipfile.BadZipFile:
            raise ApiError("not a zip file")
        names = [n for n in z.namelist() if not n.endswith("/")]
        json_names = [n for n in names if n.rsplit("/", 1)[-1] == "situation.json"]
        if len(json_names) != 1:
            raise ApiError("the zip must hold exactly one situation.json")
        prefix = json_names[0][: -len("situation.json")]
        try:
            data = json.loads(z.read(json_names[0]).decode("utf-8"))
            chars = data["characters"]
            # schema 4: situations/<P1>/<P2>/; older: situations/<you>/<opponent>/ (the mod converts it later)
            you, opp = (chara_folder(chars["p1"]), chara_folder(chars["p2"])) if "p1" in chars else \
                (chara_folder(chars["you"]), chara_folder(chars["opponent"]))
        except (ValueError, KeyError, TypeError):
            raise ApiError("situation.json in the zip is unreadable")
        base = re.sub(r"[^A-Za-z0-9_-]+", "_", prefix.strip("/").rsplit("/", 1)[-1] or f"imported_{data.get('id', 'x')}")
        dest = self.situations / you / opp / base
        n = 2
        while dest.exists():
            dest = self.situations / you / opp / f"{base}_{n}"
            n += 1
        with self.lock:
            dest.mkdir(parents=True)
            for name in names:
                if not name.startswith(prefix):
                    continue
                leaf = name[len(prefix):]
                if "/" in leaf or "\\" in leaf or leaf in ("", ".", "..") or not re.fullmatch(r"[A-Za-z0-9_.-]+", leaf):
                    continue  # only the situation's own flat files
                (dest / leaf).write_bytes(z.read(name))
        return {"path": self.rel(dest)}


def make_handler(lib: Library):
    class Handler(BaseHTTPRequestHandler):
        server_version = "SituationLibrary/1"

        def log_message(self, fmt, *args):  # quiet
            pass

        def send_json(self, obj, status=HTTPStatus.OK):
            body = json.dumps(obj).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def body(self):
            n = int(self.headers.get("Content-Length") or 0)
            if n > MAX_IMPORT:
                raise ApiError("request too large")
            return self.rfile.read(n)

        def json_body(self):
            try:
                return json.loads(self.body().decode("utf-8") or "{}")
            except ValueError:
                raise ApiError("bad JSON")

        def handle_api(self, method):
            url = urllib.parse.urlparse(self.path)
            q = dict(urllib.parse.parse_qsl(url.query))
            route = (method, url.path)
            if route == ("GET", "/api/library"):
                return self.send_json({"version": VERSION, "library": str(lib.root), "exists": lib.root.is_dir(),
                                       "situations": lib.list(), "decks": lib.list_decks()})
            if route == ("GET", "/api/situation"):
                return self.send_json(lib.detail(q.get("path", "")))
            if route == ("GET", "/api/rep_events"):
                return self.send_json({"events": lib.rep_events(q.get("file", ""))})
            if route == ("GET", "/api/names"):
                cid = int(q.get("chara", "-1"))
                return self.send_json({"moves": lib.names.moves(cid), "links": lib.names.links(cid)})
            if route == ("GET", "/api/export"):
                data, name = lib.export_zip(q.get("path", ""))
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "application/zip")
                self.send_header("Content-Disposition", f'attachment; filename="{name}"')
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                return self.wfile.write(data)
            if method == "POST":
                # a page on another site can't post here: require our own header (sent by app.js)
                if self.headers.get("X-Situation-Library") != "1":
                    raise ApiError("missing app header", HTTPStatus.FORBIDDEN)
                if url.path == "/api/import":
                    return self.send_json(lib.import_zip(self.body()))
                b = self.json_body()
                if url.path == "/api/situation/meta":
                    return self.send_json(lib.update_meta(b.get("path", ""), b))
                if url.path == "/api/situation/script":
                    return self.send_json(lib.write_script(b.get("path", ""), b.get("key", ""), str(b.get("text", ""))))
                if url.path == "/api/situation/delete":
                    return self.send_json(lib.delete(b.get("path", "")))
                if url.path == "/api/names":
                    cid, action = b.get("chara"), str(b.get("action", ""))
                    if not isinstance(cid, int) or not action or not re.fullmatch(r"[A-Za-z0-9_]+", action):
                        raise ApiError("bad character or action name")
                    lib.names.set_link(cid, action, str(b.get("notation", "")).strip()[:60])
                    return self.send_json({"ok": True, "notation": lib.names.lookup(cid, action)[0]})
                if url.path == "/api/deck":
                    return self.send_json(lib.save_deck(b))
                if url.path == "/api/deck/delete":
                    return self.send_json(lib.delete_deck(b.get("file", "")))
            raise ApiError("not found", HTTPStatus.NOT_FOUND)

        def serve_static(self):
            path = urllib.parse.urlparse(self.path).path
            name = "index.html" if path in ("/", "") else path.lstrip("/")
            target = (STATIC / name).resolve()
            if STATIC.resolve() not in target.parents or not target.is_file():
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            types = {".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".svg": "image/svg+xml"}
            data = target.read_bytes()
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", types.get(target.suffix, "application/octet-stream") + "; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def dispatch(self, method):
            try:
                if self.path.startswith("/api/"):
                    self.handle_api(method)
                elif method == "GET":
                    self.serve_static()
                else:
                    self.send_error(HTTPStatus.NOT_FOUND)
            except ApiError as e:
                self.send_json({"error": str(e)}, e.status)
            except Exception as e:  # keep the server up; show the problem in the page
                self.send_json({"error": f"{type(e).__name__}: {e}"}, HTTPStatus.INTERNAL_SERVER_ERROR)

        def do_GET(self):
            self.dispatch("GET")

        def do_POST(self):
            self.dispatch("POST")

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--library", help="the StriveFrameViewer_library folder (remembered in companion_config.json)")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()

    config = {}
    if CONFIG.is_file():
        try:
            config = json.loads(CONFIG.read_text(encoding="utf-8"))
        except ValueError:
            pass
    if args.library or config.get("library"):
        library = Path(args.library or config["library"])
    elif (HERE.parent / "GGST-Win64-Shipping.exe").is_file():
        library = NEXT_TO_GAME
    else:
        library = STEAM_LIBRARY
    if args.library:
        CONFIG.write_text(json.dumps({"library": str(library)}, indent=2) + "\n", encoding="utf-8")
    if not library.is_dir():
        print(f"Library folder not found: {library}\nStart the game with the mod once, or pass --library <path>.", file=sys.stderr)

    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(Library(library)))
    url = f"http://127.0.0.1:{args.port}/"
    print(f"Situation Library {VERSION}: {url}  (library: {library})  Ctrl+C to stop")
    if not args.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
