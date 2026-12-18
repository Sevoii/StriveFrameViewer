"""Name table: the game's internal action names -> FGC notation (design doc "Move names: FGC notation and Dustloop").

The mod's events and grading use the game's action names (NmlAtk5CFar, CmnActFDash, ...). People read and pick moves
in notation (f.S, Dash, 236P), with Dustloop as the source of truth. Four sources, in order:

  1. user links      data/names/<Character>.json, {"<action>": "<Dustloop input>"}, picked in the app for anything
                     the rules below don't cover. Committed with the repo so the table grows for everyone.
  2. normals by rule NmlAtk[Air]<digit><A-E>[Near|Far]: A = P, B = K, C = S, D = H, E = D. NmlAtk5CNear -> c.S,
                     NmlAtk5CFar -> f.S, NmlAtkAir5D -> j.H, NmlAtkAir2D -> j.2H
  3. common actions  a fixed table of CmnAct names (dash, jump, burst, RC, ...)
  4. Dustloop names  a special's internal name compared word by word with Dustloop's move names, ignoring case,
                     spaces and punctuation, with Air = Aerial: GunFlame = Gun Flame, AirBanditBringer = Aerial Bandit
                     Bringer, VolcanicViperH = H Volcanic Viper. Only a unique match counts.

Anything else is unmapped: the app lists it with the character's Dustloop moves to pick from.
"""
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
DUSTLOOP_FILE = HERE / "data" / "dustloop" / "MoveData_GGST.json"
LINKS_DIR = HERE / "data" / "names"

# mod character ID -> Dustloop's character name (IDs as in situation.cpp charaName; 32-33 not known yet)
DUSTLOOP_NAME = {
    0: "Sol Badguy", 1: "Ky Kiske", 2: "May", 3: "Axl Low", 4: "Chipp Zanuff", 5: "Potemkin", 6: "Faust",
    7: "Millia Rage", 8: "Zato-1", 9: "Ramlethal Valentine", 10: "Leo Whitefang", 11: "Nagoriyuki", 12: "Giovanna",
    13: "Anji Mito", 14: "I-No", 15: "Goldlewis Dickinson", 16: "Jack-O", 17: "Happy Chaos", 18: "Baiken",
    19: "Testament", 20: "Bridget", 21: "Sin Kiske", 22: "Bedman", 23: "Asuka R", 24: "Johnny",
    25: "Elphelt Valentine", 26: "A.B.A", 27: "Slayer", 28: "Queen Dizzy", 29: "Venom", 30: "Unika", 31: "Lucy",
    34: "Ragna the Bloodedge",
}

BUTTON = {"A": "P", "B": "K", "C": "S", "D": "H", "E": "D"}
NORMAL_RE = re.compile(r"^NmlAtk(Air)?([1-9])([A-E])(Near|Far)?$")

COMMON = {
    "CmnActFDash": "Dash", "CmnActBDash": "Backdash", "CmnActJumpPre": "Jump", "CmnActJump": "Jump",
    "CmnActAirFDash": "Airdash", "CmnActAirBDash": "Air backdash", "CmnActBurst": "Burst",
    "CmnActRomanCancel": "RC", "CmnActFWalk": "Walk forward", "CmnActBWalk": "Walk back",
    "CmnActCrouch2Stand": "Stand up", "CmnActStand2Crouch": "Crouch", "CmnActJumpLanding": "Landing",
    "CmnActLandingStiff": "Landing recovery",
}


def _words(text):
    """lower-case words: split camel case and digits, drop punctuation, Aerial -> air"""
    text = re.sub(r"([a-z])([A-Z])", r"\1 \2", text)
    text = re.sub(r"([A-Za-z])([0-9])", r"\1 \2", text)
    text = re.sub(r"([0-9])([A-Za-z])", r"\1 \2", text)
    words = [w.lower() for w in re.split(r"[^A-Za-z0-9]+", text) if w]
    return sorted("air" if w == "aerial" else w for w in words)


class Names:
    def __init__(self, dustloop_file=DUSTLOOP_FILE, links_dir=LINKS_DIR, folder_name=None):
        self.links_dir = Path(links_dir)
        self.folder_name = folder_name or (lambda cid: f"Chara{cid}")
        try:
            data = json.loads(Path(dustloop_file).read_text(encoding="utf-8"))
            self.dustloop = data.get("characters", {})
        except (OSError, ValueError):
            self.dustloop = {}

    # ---- Dustloop

    def moves(self, chara):
        """the character's Dustloop moves: [{"input", "name", "type"}], sorted by input"""
        rows = self.dustloop.get(DUSTLOOP_NAME.get(chara, ""), [])
        out = [{"input": r.get("input", ""), "name": r.get("name") or "", "type": (r.get("type") or "").lower()} for r in rows]
        return sorted((m for m in out if m["input"]), key=lambda m: m["input"])

    # ---- user links

    def _links_path(self, chara):
        return self.links_dir / f"{self.folder_name(chara)}.json"

    def links(self, chara):
        try:
            return json.loads(self._links_path(chara).read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {}

    def set_link(self, chara, action, notation):
        links = self.links(chara)
        if notation:
            links[action] = notation
        else:
            links.pop(action, None)
        path = self._links_path(chara)
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_suffix(".tmp")
        tmp.write_text(json.dumps(dict(sorted(links.items())), indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
        tmp.replace(path)

    # ---- lookup

    @staticmethod
    def normal(action):
        m = NORMAL_RE.match(action)
        if not m:
            return None
        air, digit, letter, near_far = m.groups()
        button = BUTTON[letter]
        if air:
            return f"j.{'' if digit == '5' else digit}{button}"
        if near_far and digit == "5" and button == "S":
            return "c.S" if near_far == "Near" else "f.S"
        return f"{digit}{button}"

    def by_name(self, chara, action):
        """unique Dustloop move whose name has the same words as the action"""
        want = _words(action)
        hits = [m for m in self.moves(chara) if m["name"] and _words(m["name"]) == want]
        return hits[0]["input"] if len(hits) == 1 else None

    def lookup(self, chara, action):
        """(notation, source) where source is user / rule / common / dustloop, or (None, None)"""
        if not action:
            return None, None
        link = self.links(chara).get(action)
        if link:
            return link, "user"
        n = self.normal(action)
        if n:
            return n, "rule"
        if action in COMMON:
            return COMMON[action], "common"
        n = self.by_name(chara, action)
        if n:
            return n, "dustloop"
        return None, None

    def table(self, chara, actions):
        """{action: {"notation", "source", "name"}} for the given actions (notation None when unmapped)"""
        moves = {m["input"]: m["name"] for m in self.moves(chara)}
        out = {}
        for a in sorted(set(actions)):
            n, src = self.lookup(chara, a)
            out[a] = {"notation": n, "source": src, "name": moves.get(n, "") if n else ""}
        return out


def is_move(action):
    """the events' rule for a move: any action not starting with CmnAct"""
    return bool(action) and not action.startswith("CmnAct")
