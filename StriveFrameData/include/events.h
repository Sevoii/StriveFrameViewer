#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

/*
  Event extraction (grading and similar-moments design doc, "Event extraction: the foundation").

  Turns a stream of per-frame game facts into events: a move started, its active frames, it hit, was blocked or
  whiffed, movement (dash, jump, airdash, landing), knockdown and wakeup, burst and Roman Cancel. Grading and replay
  search both read these events, so they are derived once, here.

  This file and events.cpp are pure: no game memory, no UE4SS. event_log.cpp reads the game into EvFrame each simulated
  frame, feeds the extractor and writes the events out. The desk tests (tests/desk/events_test.cpp) feed synthetic
  frames.

  Rules (first version, 14 Dec 2026; the "to verify" items are the spike questions in the design doc):
    - A move is any action whose name doesn't start with "CmnAct". A new move instance starts when the action name
      changes to one, or the same action restarts (action_time goes back). Common actions give movement events instead.
    - Active: the frame bar's own test (the character's hitbox or throw is active, or a projectile it spawned during
      this move is). Projectiles still out after the move ended stay with the move that spawned them.
    - Contact on a defender: entering hitstun or blockstun, or a new hit while already in it (hitstop rising, health
      dropping, or blockstun rising). One contact per frame; a hitstop rise on the frame right after a contact belongs
      to that contact. To verify: that hitstop always rises on the contact frame.
    - A contact is credited to the attacker's move that is active now (or was within the last few frames, for hitstop),
      else to a move whose projectile is still out, else to the current move marked "unsure".
    - Guard stance comes from the defender's common action: Mid/High guard = standing, Crouch guard = crouching,
      Air guard = air. To verify in the recorder.
    - Counter hit: the defender's counter-hit bit (+0x398 bit 8) on the contact frame. To verify which side holds it.
    - Whiff: a move instance closes (the character does something else and any projectile from it is gone) after
      having active frames and no contact. Its event carries the last active frame, so events are not always in
      frame order: sort by "f" when reading.
*/
namespace events {

// What the extractor needs from one character on one frame
struct EvSide {
  int chara = -1;
  std::string state;        // action name (get_BB_state)
  int action_time = 0;      // frames into the action
  int cmn_id = -1;          // cur_cmn_action_id (ID_CMNACT), -1 if none
  bool can_act = false;
  bool in_hitstun = false, in_blockstun = false;
  int blockstun = 0;        // raw blockstun counter (+0x6390)
  int hitstop = 0;
  bool counterhit = false;  // +0x398 bit 8
  bool hitbox_active = false;     // own hitbox or throw active (frame bar test)
  bool projectile_active = false; // an owned projectile from the current move is active
  bool old_projectile_active = false; // an owned projectile from an earlier move is active
  int pos_x = 0, pos_y = 0;       // stage-relative position units
  int hp = 0, tension = 0;
  uint16_t input = 0;
};

struct EvFrame {
  int frame = 0;      // the caller's frame number (rep frame, or recording row)
  int game_frame = 0; // the engine's GameFrame
  std::array<EvSide, 2> side;
};

struct Event {
  int frame = 0, game_frame = 0;
  std::string type;   // move, active, active_end, hit, blocked, whiff, dash, backdash, jump, air_jump, airdash,
                      // air_backdash, land, knockdown, wakeup, burst, rc
  int side = 0;       // who did it (for hit / blocked / whiff: the attacker)
  std::string move;   // action name (internal; the name table turns it into notation later)
  int move_frame = 0; // frame the move started (move, active, active_end, hit, blocked, whiff)
  int hit = 0;        // hit / blocked: contact number within the move, from 1
  bool counter = false;
  std::string stance; // blocked: standing, crouching, air ("" if unknown)
  std::string via;    // hit / blocked: hitbox, projectile or unsure
  std::string state;  // hit / blocked / knockdown / wakeup: the defender's (or own) common action
  std::array<int, 2> x{}, y{};
};

class Extractor {
public:
  void reset();
  // feed one frame; new events are appended to out
  void push(const EvFrame &f, std::vector<Event> &out);
  // close any open moves (end of a rep or recording): emits whiffs and active_end still pending
  void finish(std::vector<Event> &out);

private:
  struct Inst {
    bool open = false;
    std::string name;
    int start = 0;
    int first_active = -1, last_active = -1;
    bool active_now = false;
    int contacts = 0;
  };
  struct SideTrack {
    Inst cur;       // the move being performed
    Inst lingering; // an earlier move whose projectile is still out
    int last_contact_frame = -1000000; // as defender
  };
  bool seeded_ = false;
  EvFrame prev_;
  int last_frame_ = 0, last_game_frame_ = 0;
  std::array<SideTrack, 2> track_;

  void closeInst(Inst &inst, int side, const EvFrame &at, std::vector<Event> &out);
  Event base(const EvFrame &f, const char *type, int side) const;
};

// common-action classification (ID_CMNACT values, mirrored from arcsys.h)
bool isMoveState(const std::string &state);
const char *guardStance(int cmn_id); // "standing" / "crouching" / "air" / nullptr
bool isKnockdown(int cmn_id);        // lying down (bound, loop, quick down)
bool isWakeup(int cmn_id);           // getting up

// one event as a JSON object on one line; names[0] / names[1] label the sides ("p1"/"p2" or "you"/"opponent")
std::string toJson(const Event &e, const std::array<const char *, 2> &names);

} // namespace events
