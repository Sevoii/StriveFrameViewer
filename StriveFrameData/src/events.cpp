#include "events.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace events {

namespace {

// ID_CMNACT values (arcsys.h; event_log.cpp static_asserts that they still match)
enum : int {
  MidGuardPre = 0x52, MidGuardEnd = 0x54,
  HighGuardPre = 0x55, HighGuardEnd = 0x57,
  CrouchGuardPre = 0x58, CrouchGuardEnd = 0x5A,
  AirGuardPre = 0x5B, AirGuardEnd = 0x5D,
  BDownBound = 0x24, BDownLoop = 0x25, BDown2Stand = 0x26,
  FDownBound = 0x2A, FDownLoop = 0x2B, FDown2Stand = 0x2C,
  VDownBound = 0x30, VDownLoop = 0x31,
  QuickDown = 0x91, QuickDown2Stand = 0x92,
};

// a hit registered this many frames after the attacker's hitbox was last seen still counts as that move's (the
// hitbox can switch off on the contact frame itself)
constexpr int ATTRIB_GRACE = 2;

bool starts(const std::string &s, const char *prefix) { return s.rfind(prefix, 0) == 0; }

// common actions that are movement, by name
const char *movementType(const std::string &state) {
  if (state == "CmnActFDash") return "dash";
  if (state == "CmnActBDash") return "backdash";
  if (state == "CmnActJumpPre") return "jump";
  if (state == "CmnActAirFDash") return "airdash";
  if (state == "CmnActAirBDash") return "air_backdash";
  if (state == "CmnActBurst") return "burst";
  if (state == "CmnActRomanCancel") return "rc";
  return nullptr;
}

void appendInt(std::string &out, const char *key, long long v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), ", \"%s\": %lld", key, v);
  out += buf;
}

void appendStr(std::string &out, const char *key, const std::string &v) {
  out += ", \"";
  out += key;
  out += "\": \"";
  for (char c : v) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    out += c;
  }
  out += '"';
}

} // namespace

bool isMoveState(const std::string &state) { return !state.empty() && !starts(state, "CmnAct"); }

const char *guardStance(int id) {
  if ((id >= MidGuardPre && id <= MidGuardEnd) || (id >= HighGuardPre && id <= HighGuardEnd)) return "standing";
  if (id >= CrouchGuardPre && id <= CrouchGuardEnd) return "crouching";
  if (id >= AirGuardPre && id <= AirGuardEnd) return "air";
  return nullptr;
}

bool isKnockdown(int id) {
  switch (id) {
  case BDownBound: case BDownLoop: case FDownBound: case FDownLoop: case VDownBound: case VDownLoop: case QuickDown:
    return true;
  default:
    return false;
  }
}

bool isWakeup(int id) { return id == BDown2Stand || id == FDown2Stand || id == QuickDown2Stand; }

void Extractor::reset() {
  seeded_ = false;
  track_ = {};
}

Event Extractor::base(const EvFrame &f, const char *type, int side) const {
  Event e;
  e.frame = f.frame;
  e.game_frame = f.game_frame;
  e.type = type;
  e.side = side;
  for (int s = 0; s < 2; ++s) {
    e.x[s] = f.side[s].pos_x;
    e.y[s] = f.side[s].pos_y;
  }
  return e;
}

void Extractor::closeInst(Inst &inst, int side, const EvFrame &at, std::vector<Event> &out) {
  if (!inst.open) return;
  if (inst.first_active >= 0) {
    // positions are from the frame the move closed on (the last active frame's aren't kept)
    Event e = base(at, "active_end", side);
    e.frame = inst.last_active;
    e.game_frame = last_game_frame_ - (last_frame_ - inst.last_active);
    e.move = inst.name;
    e.move_frame = inst.start;
    out.push_back(e);
    if (inst.contacts == 0) {
      e.type = "whiff";
      out.push_back(e);
    }
  }
  inst = Inst{};
}

void Extractor::push(const EvFrame &f, std::vector<Event> &out) {
  if (!seeded_) {
    // first frame: nothing to compare with. A move already under way is tracked without a "move" event.
    seeded_ = true;
    for (int s = 0; s < 2; ++s) {
      auto &t = track_[s];
      t = SideTrack{};
      if (isMoveState(f.side[s].state)) {
        t.cur.open = true;
        t.cur.name = f.side[s].state;
        t.cur.start = f.frame;
      }
    }
    prev_ = f;
    last_frame_ = f.frame;
    last_game_frame_ = f.game_frame;
    return;
  }

  // closeInst stamps events relative to the last frame seen
  last_frame_ = f.frame;
  last_game_frame_ = f.game_frame;

  // 1. action changes: open and close move instances, movement and common-action events
  std::array<Inst, 2> closing{};
  for (int s = 0; s < 2; ++s) {
    const EvSide &now = f.side[s], &was = prev_.side[s];
    auto &t = track_[s];
    const bool changed = now.state != was.state || now.action_time < was.action_time;
    if (changed) {
      if (t.cur.open) {
        if (was.projectile_active) {
          // its projectile is still out: keep the move until the projectile is gone
          closeInst(t.lingering, s, f, out);
          t.lingering = t.cur;
          t.lingering.active_now = false;
        } else {
          closing[s] = t.cur; // finalised after this frame's contacts (a hit can land on the change frame)
        }
        t.cur = Inst{};
      }
      if (isMoveState(now.state)) {
        t.cur.open = true;
        t.cur.name = now.state;
        t.cur.start = f.frame;
        Event e = base(f, "move", s);
        e.move = now.state;
        e.move_frame = f.frame;
        out.push_back(e);
      } else if (now.state != was.state) {
        if (const char *type = movementType(now.state)) out.push_back(base(f, type, s));
        else if (now.state == "CmnActJump" && was.state != "CmnActJumpPre" && now.pos_y > 0) out.push_back(base(f, "air_jump", s));
      }
    }
    if (was.pos_y > 0 && now.pos_y == 0) {
      Event e = base(f, "land", s);
      e.state = now.state;
      out.push_back(e);
    }
    if (isKnockdown(now.cmn_id) && !isKnockdown(was.cmn_id)) {
      Event e = base(f, "knockdown", s);
      e.state = now.state;
      out.push_back(e);
    }
    if (isWakeup(now.cmn_id) && !isWakeup(was.cmn_id)) {
      Event e = base(f, "wakeup", s);
      e.state = now.state;
      out.push_back(e);
    }
  }

  // 2. active frames
  for (int s = 0; s < 2; ++s) {
    const EvSide &now = f.side[s];
    auto &t = track_[s];
    if (t.cur.open) {
      const bool active = now.hitbox_active || now.projectile_active;
      if (active) {
        if (t.cur.first_active < 0) {
          t.cur.first_active = f.frame;
          Event e = base(f, "active", s);
          e.move = t.cur.name;
          e.move_frame = t.cur.start;
          out.push_back(e);
        }
        t.cur.last_active = f.frame;
      }
      t.cur.active_now = active;
    }
    if (t.lingering.open) {
      if (now.old_projectile_active) t.lingering.last_active = f.frame;
      t.lingering.active_now = now.old_projectile_active;
    }
  }

  // 3. contacts: each side as the defender
  for (int d = 0; d < 2; ++d) {
    const int a = 1 - d;
    const EvSide &now = f.side[d], &was = prev_.side[d];
    const bool entered = (now.in_hitstun && !was.in_hitstun) || (now.in_blockstun && !was.in_blockstun);
    const bool hp_drop = (now.in_hitstun || now.in_blockstun) && now.hp < was.hp;
    const bool hitstop_rise = now.hitstop > was.hitstop;
    const bool blockstun_rise = now.in_blockstun && now.blockstun > was.blockstun;
    bool contact = (now.in_hitstun || now.in_blockstun) && (entered || hp_drop || hitstop_rise || blockstun_rise);
    auto &dt = track_[d];
    // the hitstop of a contact can show up a frame after the stun does: same contact
    if (contact && !entered && !hp_drop && dt.last_contact_frame >= f.frame - 1) contact = false;
    if (!contact) continue;
    dt.last_contact_frame = f.frame;

    auto &at = track_[a];
    const EvSide &att = f.side[a];
    Inst *inst = nullptr;
    const char *via = "unsure";
    if (at.cur.open && at.cur.last_active >= f.frame - ATTRIB_GRACE) {
      inst = &at.cur;
      via = (att.hitbox_active || !att.projectile_active) ? "hitbox" : "projectile";
    } else if (closing[a].open && closing[a].last_active >= f.frame - 1 - ATTRIB_GRACE) {
      inst = &closing[a];
      via = prev_.side[a].hitbox_active || !prev_.side[a].projectile_active ? "hitbox" : "projectile";
    } else if (at.lingering.open) {
      inst = &at.lingering;
      via = "projectile";
    } else if (at.cur.open) {
      inst = &at.cur;
    } else if (closing[a].open) {
      inst = &closing[a];
    }

    Event e = base(f, now.in_hitstun ? "hit" : "blocked", a);
    if (inst) {
      e.move = inst->name;
      e.move_frame = inst->start;
      e.hit = ++inst->contacts;
    }
    e.via = via;
    e.counter = now.counterhit;
    e.state = now.state;
    if (!now.in_hitstun) {
      const char *stance = guardStance(now.cmn_id);
      e.stance = stance ? stance : "";
    }
    out.push_back(e);
  }

  for (int s = 0; s < 2; ++s) closeInst(closing[s], s, f, out);
  for (int s = 0; s < 2; ++s) {
    auto &t = track_[s];
    if (t.lingering.open && !t.lingering.active_now) closeInst(t.lingering, s, f, out);
  }
  prev_ = f;
}

void Extractor::finish(std::vector<Event> &out) {
  if (!seeded_) return;
  for (int s = 0; s < 2; ++s) {
    closeInst(track_[s].cur, s, prev_, out);
    closeInst(track_[s].lingering, s, prev_, out);
  }
}

std::string toJson(const Event &e, const std::array<const char *, 2> &names) {
  std::string out = "{";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "\"f\": %d, \"gf\": %d", e.frame, e.game_frame);
  out += buf;
  appendStr(out, "type", e.type);
  appendStr(out, "side", names[e.side]);
  const bool contact = e.type == "hit" || e.type == "blocked";
  if (contact) appendStr(out, "target", names[1 - e.side]);
  if (!e.move.empty() || contact) {
    appendStr(out, "move", e.move);
    appendInt(out, "move_f", e.move_frame);
  }
  if (contact) {
    appendInt(out, "hit", e.hit);
    out += e.counter ? ", \"counter\": true" : ", \"counter\": false";
    appendStr(out, "via", e.via);
    if (e.type == "blocked") appendStr(out, "stance", e.stance);
  }
  if (!e.state.empty()) appendStr(out, "state", e.state);
  std::snprintf(buf, sizeof(buf), ", \"x\": [%d, %d], \"y\": [%d, %d]", e.x[0], e.x[1], e.y[0], e.y[1]);
  out += buf;
  appendInt(out, "dist", std::llabs(static_cast<long long>(e.x[0]) - e.x[1]));
  return out + "}";
}

} // namespace events
