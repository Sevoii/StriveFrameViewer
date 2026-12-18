#pragma once

#include "events.h"
#include "json_lite.h"

#include <array>
#include <string>
#include <vector>

/*
  Drill grading (design doc "Situation Library: grading, events and similar moments", sections "The query language" and
  "Drill grading"). A situation's "success" list in situation.json holds conditions; a rep passes when every condition
  that applies passes. No list = ungraded, as before.

  A condition, all keys optional except "event":
    {
      "label":    "Block the overhead standing",   shown in game when it fails (default: built from the fields)
      "event":    "blocked",                        any event type (hit, blocked, whiff, move, dash, jump, ...)
      "attacker": "opponent",                       who does it: you / opponent (default: any). For hit and blocked,
                                                    the one hitting; for other events, the one doing it
      "move":     "j.H",                            what to show; matched against the event's move when "actions" is
                                                    missing ("any" or missing = any move)
      "actions":  ["NmlAtkAir5D"],                  the game's action names this move covers (the companion fills it
                                                    from the name table)
      "stance":   "standing",                       blocked only: standing / crouching / air
      "hit":      1,                                only this contact number of a multi-hit move
      "counter":  true,                             hit only: must (true) or must not (false) be a counter hit
      "from":     "takeover",                       the anchor the window counts from (below; default "takeover", so
                                                    the recorded lead-in you only watch never counts)
      "within":   [0, 20],                          frames after the anchor, inclusive (default: to the end of the rep)
      "not":      true,                             pass if it does NOT happen in the window
      "when":     {"mixup": 1, "option": 2},        only applies when that option came up (or {"option": "low"} by name)
      "name":     "punish"                          later conditions can count from this one: "from": "punish"
    }

  Anchors, in rep frames (0 = the rebuilt frame; events on the first simulated frame have f = 1):
    "start"          0
    "takeover"       the first frame you play (lead_in + 1)
    "mixup:N"        the first frame of the Nth mixup in opponent.txt (1-based), whichever option came up
    "option:NAME"    the first frame of the mixup option named NAME (situation.json "mixup_names"); the condition is
                     skipped when that option didn't come up
    a name           the frame of the event that an earlier condition with that "name" matched (it must have passed)

  A "happens" condition passes on the first matching event in its window. A "not" condition fails on the first matching
  event in its window and passes otherwise. Each result says why, e.g. "blocked crouching, needed standing" or
  "hit 4f after the window closed".
*/
namespace grading {

struct Condition {
  std::string label, event, attacker, move, stance, from = "takeover", name;
  std::vector<std::string> actions;
  int hit = 0;          // 0 = any
  int counter = -1;     // -1 any, 0 must not, 1 must
  int lo = 0, hi = -1;  // window; hi < 0 = open-ended
  bool negate = false;
  int when_mixup = 0, when_option = 0; // 1-based; 0 = always
  std::string when_option_name;
};

// parse the "success" array; false with a message naming the condition when something is wrong
bool parse(const jsonlite::Value &success, const std::vector<std::vector<std::string>> &mixup_names,
           std::vector<Condition> &out, std::string &error);

// what the rep knew about itself
struct RepInfo {
  int you_side = 0;                // engine side that is "you" (events use engine sides)
  int takeover = 0;                // rep frame you start playing
  int frames = 0;                  // rep frames simulated when it ended
  std::vector<int> mixup_starts;   // rep frame each mixup started, -1 if skipped (one entry per mixup, in order)
  std::vector<int> mixup_chosen;   // 1-based option per mixup, -1 if skipped
  std::vector<std::vector<std::string>> mixup_names; // per mixup, per option ("" unnamed)
};

struct Result {
  enum Status { Pass, Fail, Skipped } status = Skipped;
  int frame = -1;      // the frame it was decided on (-1 = the rep end)
  std::string reason;  // why, in words
};

struct Grade {
  bool graded = false; // false when there were no conditions
  bool pass = true;
  std::vector<Result> results;
  int first_fail = -1; // index of the first failed condition
};

Grade evaluate(const std::vector<Condition> &conds, const std::vector<events::Event> &evs, const RepInfo &rep);

// the last rep frame any condition could still be waiting on (so the rep isn't reset before its windows close);
// -1 when every condition is open-ended or there are none
int horizon(const std::vector<Condition> &conds, const RepInfo &rep);

// a short description of a condition ("opponent's j.H blocked standing, 0-20f after takeover")
std::string describe(const Condition &c);

// the "result"/"conditions" fields for reps.jsonl (without the leading comma). Each condition carries "what" (its label
// or description), so the rep still reads right after the conditions are edited.
std::string toJson(const Grade &g, const std::vector<Condition> &conds);

} // namespace grading
