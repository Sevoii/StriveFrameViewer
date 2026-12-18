// Desk test for the event extractor (StriveFrameData/src/events.cpp): synthetic frame streams, checked event by event.
#include "../../StriveFrameData/src/events.cpp"

#include <cassert>
#include <iostream>
#include <map>

using namespace events;

namespace {

int failures = 0;
#define CHECK(cond)                                                                                                    \
  do {                                                                                                                 \
    if (!(cond)) {                                                                                                     \
      std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n";                                                         \
      ++failures;                                                                                                      \
    }                                                                                                                  \
  } while (0)

EvSide idle(int x) {
  EvSide s;
  s.state = "CmnActStand";
  s.cmn_id = 0;
  s.can_act = true;
  s.pos_x = x;
  s.hp = 420;
  s.action_time = 1;
  return s;
}

struct Run {
  Extractor ex;
  std::vector<Event> ev;
  std::vector<EvFrame> frames;
  int n = 0;
  EvFrame cur;
  Run() {
    cur.side = {idle(-200000), idle(200000)};
  }
  // push the current frame and move on (action_time advances unless the action changed)
  void step() {
    cur.frame = n;
    cur.game_frame = 1000 + n;
    ex.push(cur, ev);
    frames.push_back(cur);
    ++n;
    for (auto &s : cur.side) ++s.action_time;
  }
  void set(int side, const char *state, int cmn = -1) {
    cur.side[side].state = state;
    cur.side[side].cmn_id = cmn;
    cur.side[side].action_time = 1;
  }
  void finish() { ex.finish(ev); }
  std::vector<Event> of(const std::string &type) const {
    std::vector<Event> out;
    for (const auto &e : ev) {
      if (e.type == type) out.push_back(e);
    }
    return out;
  }
  void dump() const {
    for (const auto &e : ev) std::cerr << "    " << toJson(e, {"p1", "p2"}) << "\n";
  }
};

// P1 5K (NmlAtk5B) blocked standing: active frames 5-7, P2 guards from 6
void blockedStanding() {
  Run r;
  r.step(); // 0 seed
  r.set(0, "NmlAtk5B");
  r.cur.side[0].can_act = false;
  for (int i = 1; i <= 20; ++i) {
    r.cur.side[0].hitbox_active = i >= 5 && i <= 7;
    if (i == 6) {
      r.set(1, "CmnActMidGuardPre", 0x52);
      r.cur.side[1].in_blockstun = true;
      r.cur.side[1].blockstun = 12;
      r.cur.side[1].hitstop = 11;
    } else if (i > 6 && i < 18) {
      r.cur.side[1].hitstop = std::max(0, r.cur.side[1].hitstop - 1);
      r.cur.side[1].blockstun -= 1;
    } else if (i == 18) {
      r.set(1, "CmnActStand", 0);
      r.cur.side[1].in_blockstun = false;
    }
    r.step();
  }
  r.set(0, "CmnActStand", 0);
  r.cur.side[0].hitbox_active = false;
  r.step();
  r.finish();
  std::cerr << "blockedStanding\n";
  r.dump();
  auto moves = r.of("move"), blocks = r.of("blocked"), ends = r.of("active_end"), actives = r.of("active");
  CHECK(moves.size() == 1 && moves[0].move == "NmlAtk5B" && moves[0].frame == 1 && moves[0].side == 0);
  CHECK(actives.size() == 1 && actives[0].frame == 5);
  CHECK(blocks.size() == 1 && blocks[0].frame == 6 && blocks[0].side == 0 && blocks[0].hit == 1 &&
        blocks[0].stance == "standing" && blocks[0].via == "hitbox" && blocks[0].move == "NmlAtk5B");
  CHECK(ends.size() == 1 && ends[0].frame == 7);
  CHECK(r.of("whiff").empty());
  CHECK(r.of("hit").empty());
}

// P1 f.S (NmlAtk5CFar) whiffs: active 8-10, no contact
void whiff() {
  Run r;
  r.step();
  r.set(0, "NmlAtk5CFar");
  for (int i = 1; i <= 25; ++i) {
    r.cur.side[0].hitbox_active = i >= 8 && i <= 10;
    r.step();
  }
  r.set(0, "CmnActStand", 0);
  r.cur.side[0].hitbox_active = false;
  r.step();
  std::cerr << "whiff\n";
  r.dump();
  auto w = r.of("whiff");
  CHECK(w.size() == 1 && w[0].frame == 10 && w[0].move == "NmlAtk5CFar" && w[0].move_frame == 1 && w[0].side == 0);
}

// P1 2D (NmlAtk2D) hits twice; hitstop shows a frame after the first stun frame (same contact); second hit drops hp
void multiHit() {
  Run r;
  r.step();
  r.set(0, "NmlAtk2D");
  for (int i = 1; i <= 30; ++i) {
    auto &d = r.cur.side[1];
    r.cur.side[0].hitbox_active = (i >= 6 && i <= 7) || (i >= 12 && i <= 13);
    if (i == 6) {
      r.set(1, "CmnActNokezoriCrouchLv2", 0x1D);
      d.in_hitstun = true;
      d.hp = 400;
    } else if (i == 7) {
      d.hitstop = 10; // late hitstop: must not count as a second hit
    } else if (i == 12) {
      d.hp = 385;
      d.hitstop = 10;
    } else if (i == 22) {
      r.set(1, "CmnActStand", 0);
      d.in_hitstun = false;
      d.hitstop = 0;
    } else if (d.hitstop > 0) {
      --d.hitstop;
    }
    r.step();
  }
  r.set(0, "CmnActStand", 0);
  r.cur.side[0].hitbox_active = false;
  r.step();
  std::cerr << "multiHit\n";
  r.dump();
  auto hits = r.of("hit");
  CHECK(hits.size() == 2);
  if (hits.size() == 2) {
    CHECK(hits[0].frame == 6 && hits[0].hit == 1 && hits[0].move == "NmlAtk2D" && hits[0].side == 0);
    CHECK(hits[1].frame == 12 && hits[1].hit == 2);
  }
  CHECK(r.of("whiff").empty());
}

// movement: dash, then jump (JumpPre, Jump in the air), airdash, landing; burst; roman cancel
void movement() {
  Run r;
  r.step();
  r.set(0, "CmnActFDash", 0xC);
  r.step();
  r.step();
  r.set(0, "CmnActJumpPre", 0x6);
  r.step();
  r.set(0, "CmnActJump", 0x7);
  r.cur.side[0].pos_y = 1000;
  r.step();
  r.set(0, "CmnActAirFDash", 0x10);
  r.step();
  r.set(0, "CmnActJump", 0x7); // air jump: Jump again, not from JumpPre... from AirFDash
  r.step();
  r.cur.side[0].pos_y = 0;
  r.set(0, "CmnActJumpLanding", 0x8);
  r.step();
  r.set(1, "CmnActBDash", 0xE);
  r.step();
  r.set(1, "CmnActBurst", 0x67);
  r.step();
  r.set(1, "CmnActRomanCancel", 0x68);
  r.step();
  std::cerr << "movement\n";
  r.dump();
  CHECK(r.of("dash").size() == 1 && r.of("dash")[0].frame == 1);
  CHECK(r.of("jump").size() == 1 && r.of("jump")[0].frame == 3);
  CHECK(r.of("airdash").size() == 1);
  CHECK(r.of("air_jump").size() == 1 && r.of("air_jump")[0].frame == 6);
  CHECK(r.of("land").size() == 1 && r.of("land")[0].frame == 7);
  CHECK(r.of("backdash").size() == 1 && r.of("backdash")[0].side == 1);
  CHECK(r.of("burst").size() == 1 && r.of("rc").size() == 1);
  CHECK(r.of("move").empty());
}

// a projectile from P1's special outlives the move and hits later: credited to the special via the projectile
void projectile() {
  Run r;
  r.step();
  r.set(0, "GunFlame");
  for (int i = 1; i <= 40; ++i) {
    auto &a = r.cur.side[0];
    if (i == 16) r.set(0, "CmnActStand", 0);
    a.projectile_active = i >= 10 && i < 16;
    a.old_projectile_active = i >= 16 && i <= 26;
    if (i == 25) {
      r.set(1, "CmnActNokezoriHighLv3", 0x14);
      r.cur.side[1].in_hitstun = true;
      r.cur.side[1].hp = 380;
      r.cur.side[1].hitstop = 9;
    }
    r.step();
  }
  r.finish();
  std::cerr << "projectile\n";
  r.dump();
  auto hits = r.of("hit");
  CHECK(hits.size() == 1 && hits[0].move == "GunFlame" && hits[0].via == "projectile" && hits[0].frame == 25);
  CHECK(r.of("whiff").empty());
  auto ends = r.of("active_end");
  CHECK(ends.size() == 1 && ends[0].frame == 26);
}

// a projectile that never touches anything: whiff once it's gone, not when the move ends
void projectileWhiff() {
  Run r;
  r.step();
  r.set(0, "GunFlame");
  for (int i = 1; i <= 40; ++i) {
    auto &a = r.cur.side[0];
    if (i == 16) r.set(0, "CmnActStand", 0);
    a.projectile_active = i >= 10 && i < 16;
    a.old_projectile_active = i >= 16 && i <= 30;
    r.step();
  }
  std::cerr << "projectileWhiff\n";
  r.dump();
  auto w = r.of("whiff");
  CHECK(w.size() == 1 && w[0].frame == 30);
}

// a hit landing on the frame the attacker's action changes (gatling on contact) stays with the old move
void hitOnChangeFrame() {
  Run r;
  r.step();
  r.set(0, "NmlAtk5A");
  for (int i = 1; i <= 6; ++i) {
    r.cur.side[0].hitbox_active = i >= 4;
    r.step();
  }
  r.set(0, "NmlAtk5B");
  r.cur.side[0].hitbox_active = false;
  r.set(1, "CmnActNokezoriHighLv1", 0x12);
  r.cur.side[1].in_hitstun = true;
  r.cur.side[1].hp = 410;
  r.step();
  for (int i = 0; i < 5; ++i) r.step();
  r.finish();
  std::cerr << "hitOnChangeFrame\n";
  r.dump();
  auto hits = r.of("hit");
  CHECK(hits.size() == 1 && hits[0].move == "NmlAtk5A");
  auto w = r.of("whiff");
  CHECK(w.size() == 0 || (w.size() == 1 && w[0].move == "NmlAtk5B")); // 5B never went active: no whiff either
  CHECK(w.empty());
}

// the same normal twice in a row (5P 5P): two move instances
void repeat() {
  Run r;
  r.step();
  r.set(0, "NmlAtk5A");
  for (int i = 0; i < 8; ++i) r.step();
  r.set(0, "NmlAtk5A"); // action_time back to 1
  for (int i = 0; i < 8; ++i) r.step();
  std::cerr << "repeat\n";
  r.dump();
  CHECK(r.of("move").size() == 2);
}

// knockdown and wakeup, crouch block stance, counter-hit flag
void knockdownAndStances() {
  Run r;
  r.step();
  r.set(0, "NmlAtk2D");
  r.cur.side[0].hitbox_active = true;
  r.set(1, "CmnActCrouchGuardPre", 0x58);
  r.cur.side[1].in_blockstun = true;
  r.cur.side[1].blockstun = 10;
  r.step();
  r.cur.side[0].hitbox_active = false;
  r.set(1, "CmnActStand", 0);
  r.cur.side[1].in_blockstun = false;
  r.step();
  r.set(0, "NmlAtk2D");
  r.cur.side[0].hitbox_active = true;
  r.set(1, "CmnActFDownUpper", 0x27);
  r.cur.side[1].in_hitstun = true;
  r.cur.side[1].counterhit = true;
  r.cur.side[1].hp = 350;
  r.step();
  r.cur.side[0].hitbox_active = false;
  r.cur.side[1].counterhit = false;
  r.set(1, "CmnActFDownBound", 0x2A);
  r.step();
  r.set(1, "CmnActFDownLoop", 0x2B);
  r.step();
  r.set(1, "CmnActFDown2Stand", 0x2C);
  r.cur.side[1].in_hitstun = false;
  r.step();
  r.finish();
  std::cerr << "knockdownAndStances\n";
  r.dump();
  auto b = r.of("blocked");
  CHECK(b.size() == 1 && b[0].stance == "crouching");
  auto h = r.of("hit");
  CHECK(h.size() == 1 && h[0].counter && h[0].hit == 1);
  CHECK(r.of("knockdown").size() == 1 && r.of("knockdown")[0].frame == 4);
  CHECK(r.of("wakeup").size() == 1 && r.of("wakeup")[0].frame == 6);
}

// JSON form
void json() {
  Event e;
  e.frame = 12;
  e.game_frame = 3400;
  e.type = "blocked";
  e.side = 1;
  e.move = "NmlAtkAir5D";
  e.move_frame = 3;
  e.hit = 1;
  e.via = "hitbox";
  e.stance = "standing";
  e.state = "CmnActMidGuardPre";
  e.x = {-100000, 50000};
  const std::string j = toJson(e, {"you", "opponent"});
  std::cerr << j << "\n";
  CHECK(j == "{\"f\": 12, \"gf\": 3400, \"type\": \"blocked\", \"side\": \"opponent\", \"target\": \"you\", \"move\": \"NmlAtkAir5D\", "
             "\"move_f\": 3, \"hit\": 1, \"counter\": false, \"via\": \"hitbox\", \"stance\": \"standing\", "
             "\"state\": \"CmnActMidGuardPre\", \"x\": [-100000, 50000], \"y\": [0, 0], \"dist\": 150000}");
}

} // namespace

int main() {
  blockedStanding();
  whiff();
  multiHit();
  movement();
  projectile();
  projectileWhiff();
  hitOnChangeFrame();
  repeat();
  knockdownAndStances();
  json();
  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return 1;
  }
  std::cerr << "all event checks passed\n";
  return 0;
}
