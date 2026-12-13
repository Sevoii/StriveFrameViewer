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

HERE = Path(__file__).resolve().parent
STATIC = HERE / "static"
CONFIG = HERE / "companion_config.json"
DEFAULT_LIBRARY = Path(r"C:\Program Files (x86)\Steam\steamapps\common\GUILTY GEAR STRIVE\RED\Binaries\Win64\StriveFrameViewer_library")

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


SCRIPT_FILES = {"opponent": "opponent.txt", "you_lead_in": "you_lead_in.txt", "you_reference": "you_reference.txt"}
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
        you, opp = rel.split("/")[:2]
        item = {"path": rel, "you": you, "opponent": opp, "folder": folder.name}
        try:
            data = json.loads((folder / "situation.json").read_text(encoding="utf-8"))
        except (OSError, ValueError) as e:
            item.update(name=folder.name, error=f"situation.json unreadable: {e}")
            return item
        start = data.get("start", {})
        opp_json = data.get("opponent", {})
        then = opp_json.get("then") if "script" in opp_json else ((opp_json.get("options") or [{}])[0].get("then"))
        mixups = False
        if (folder / "opponent.txt").is_file():
            mixups = bool(re.search(r"^\s*startmix\b", (folder / "opponent.txt").read_text(encoding="utf-8", errors="replace"), re.M))
        r = reps.get(rel, [])
        item.update(
            name=data.get("name", folder.name), notes=data.get("notes", ""), tags=data.get("tags", []),
            created=data.get("created", ""), schema=data.get("schema"), game_build=data.get("game_build", ""),
            lead_in=start.get("frames_before_tag", 0), length=data.get("length_frames", 0), then=then or "idle",
            source=data.get("source", {}), mixups=mixups, scripted="script" in opp_json,
            reps={"count": len(r), "drifts": sum(1 for x in r if x.get("drift_frame") is not None),
                  "last": r[-1]["time"] if r else None},
        )
        if data.get("schema") not in (2, 3):
            item["error"] = f"schema {data.get('schema')} isn't loaded by the mod (re-tag it)"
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
        scripts = {}
        for key, file in SCRIPT_FILES.items():
            p = folder / file
            if p.is_file():
                scripts[key] = p.read_text(encoding="utf-8", errors="replace")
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
                    context.append({"you": v[col.get("you_state", 0)], "opp": v[col.get("opp_state", 0)]})
        reps = self.reps().get(rel, [])
        return {"summary": self.summary(folder, {rel: reps}), "json": data, "scripts": scripts, "context": context,
                "reps": reps[-50:]}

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
            if "then" in body:
                if body["then"] not in THEN_VALUES:
                    raise ApiError(f"then must be one of {', '.join(THEN_VALUES)}")
                opp = data.setdefault("opponent", {})
                if "script" in opp:
                    opp["then"] = body["then"]
                else:
                    for option in opp.get("options", []):
                        option["then"] = body["then"]
            self.write_json(folder / "situation.json", data)
        return self.summary(folder, self.reps())

    def write_script(self, rel, key, text):
        folder = self.folder(rel)
        if key not in SCRIPT_FILES:
            raise ApiError("unknown script")
        if not (folder / SCRIPT_FILES[key]).is_file():
            raise ApiError("this situation has no Eddienput scripts (saved before schema 3)")
        if len(text) > 1_000_000:
            raise ApiError("script too long")
        with self.lock:
            tmp = folder / (SCRIPT_FILES[key] + ".tmp")
            tmp.write_text(text.replace("\r\n", "\n"), encoding="utf-8", newline="\n")
            os.replace(tmp, folder / SCRIPT_FILES[key])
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
            you, opp = chara_folder(data["characters"]["you"]), chara_folder(data["characters"]["opponent"])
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
                return self.send_json({"library": str(lib.root), "exists": lib.root.is_dir(),
                                       "situations": lib.list(), "decks": lib.list_decks()})
            if route == ("GET", "/api/situation"):
                return self.send_json(lib.detail(q.get("path", "")))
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
    library = Path(args.library or config.get("library") or DEFAULT_LIBRARY)
    if args.library:
        CONFIG.write_text(json.dumps({"library": str(library)}, indent=2) + "\n", encoding="utf-8")
    if not library.is_dir():
        print(f"Library folder not found: {library}\nStart the game with the mod once, or pass --library <path>.", file=sys.stderr)

    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(Library(library)))
    url = f"http://127.0.0.1:{args.port}/"
    print(f"Situation Library: {url}  (library: {library})  Ctrl+C to stop")
    if not args.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
