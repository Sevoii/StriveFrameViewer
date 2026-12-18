// Desk test for drill grading (StriveFrameData/src/grading.cpp): conditions parsed from JSON, graded against events.
#include "../../StriveFrameData/src/events.cpp"
#include "../../StriveFrameData/src/grading.cpp"

#include <iostream>

using namespace grading;

namespace {

int failures = 0;
#define CHECK(cond)                                                                                                    \
  do {                                                                                                                 \
    if (!(cond)) {                                                                                                     \
      std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n";                                                         \
      ++failures;                                                                                                      \
    }                                                                                                                  \
  } while (0)

// you are engine side 1 (P2) in these tests, so side mapping is exercised
constexpr int YOU = 1, OPP = 0;

events::Event ev(int frame, const char *type, int side, const char *move = "", const char *stance = "", int hit = 1, bool counter = false) {
  events::Event e;
  e.frame = frame;
  e.type = type;
  e.side = side;
  e.move = move;
  e.stance = stance;
  e.hit = hit;
  e.counter = counter;
  return e;
}

std::vector<Condition> conds(const std::string &json, const std::vector<std::vector<std::string>> &names = {}, std::string *err = nullptr) {
  jsonlite::Value v;
  std::string error;
  if (!jsonlite::Parser(json).parse(v, error)) {
    std::cerr << "bad test json: " << error << "\n";
    ++failures;
    return {};
  }
  std::vector<Condition> out;
  if (!parse(v, names, out, error)) {
    if (err) *err = error;
    else {
      std::cerr << "parse failed: " << error << "\n";
      ++failures;
    }
  }
  return out;
}

RepInfo rep(int frames = 200) {
  RepInfo r;
  r.you_side = YOU;
  r.takeover = 31;
  r.frames = frames;
  return r;
}

void show(const char *name, const std::vector<Condition> &cs, const Grade &g) {
  std::cerr << name << ": " << (g.graded ? (g.pass ? "PASS" : "FAIL") : "ungraded") << "\n";
  for (size_t i = 0; i < g.results.size(); ++i) {
    const auto &r = g.results[i];
    std::cerr << "    [" << (r.status == Result::Pass ? "pass" : r.status == Result::Fail ? "fail" : "skip") << "] "
              << describe(cs[i]) << " -> " << r.reason << "\n";
  }
}

// block j.H standing within 20f of takeover, and don't get hit
void blockStanding() {
  const auto cs = conds(R"([
    {"event": "blocked", "attacker": "opponent", "move": "j.H", "actions": ["NmlAtkAir5D"], "stance": "standing", "from": "takeover", "within": [0, 20]},
    {"event": "hit", "attacker": "opponent", "not": true}
  ])");
  {
    const auto g = evaluate(cs, {ev(40, "blocked", OPP, "NmlAtkAir5D", "standing")}, rep());
    show("blockStanding pass", cs, g);
    CHECK(g.graded && g.pass && g.results[0].frame == 40);
  }
  {
    const auto g = evaluate(cs, {ev(40, "blocked", OPP, "NmlAtkAir5D", "crouching")}, rep());
    show("blockStanding crouched", cs, g);
    CHECK(!g.pass && g.first_fail == 0 && g.results[0].reason == "blocked crouching, needed standing");
  }
  {
    const auto g = evaluate(cs, {ev(55, "blocked", OPP, "NmlAtkAir5D", "standing")}, rep());
    show("blockStanding late", cs, g);
    CHECK(!g.pass && g.results[0].reason == "blocked 4f after the window closed");
  }
  {
    const auto g = evaluate(cs, {ev(40, "hit", OPP, "NmlAtkAir5D")}, rep());
    show("blockStanding got hit", cs, g);
    CHECK(!g.pass && g.results[0].reason == "got hit by NmlAtkAir5D instead of blocking" && g.results[1].status == Result::Fail);
    CHECK(g.results[1].frame == 40);
  }
  {
    // your own block events (side YOU attacking) must not count for "attacker: opponent"
    const auto g = evaluate(cs, {ev(40, "blocked", YOU, "NmlAtkAir5D", "standing")}, rep());
    CHECK(!g.pass);
  }
}

// whiff punish: your 2D or f.S must hit within 15f of the opponent's whiff (a named anchor)
void namedAnchor() {
  const auto cs = conds(R"([
    {"event": "whiff", "attacker": "opponent", "move": "f.S", "actions": ["NmlAtk5CFar"], "name": "whiff"},
    {"event": "hit", "attacker": "you", "move": "2D", "actions": ["NmlAtk2D", "NmlAtk5CFar"], "from": "whiff", "within": [0, 15]}
  ])");
  {
    const auto g = evaluate(cs, {ev(50, "whiff", OPP, "NmlAtk5CFar"), ev(60, "hit", YOU, "NmlAtk2D")}, rep());
    show("namedAnchor pass", cs, g);
    CHECK(g.pass);
  }
  {
    const auto g = evaluate(cs, {ev(50, "whiff", OPP, "NmlAtk5CFar"), ev(70, "blocked", YOU, "NmlAtk2D", "crouching")}, rep());
    show("namedAnchor too slow", cs, g);
    CHECK(!g.pass && g.results[1].reason == "didn't happen in frames 50-65");
  }
  {
    const auto g = evaluate(cs, {ev(60, "hit", YOU, "NmlAtk2D")}, rep());
    show("namedAnchor no whiff", cs, g);
    CHECK(!g.pass && g.results[1].reason == "\"whiff\" didn't happen");
  }
  {
    const auto g = evaluate(cs, {ev(50, "whiff", OPP, "NmlAtk5CFar"), ev(58, "hit", YOU, "NmlAtk5A")}, rep());
    show("namedAnchor wrong move", cs, g);
    CHECK(!g.pass && g.results[1].reason == "hit with NmlAtk5A instead of 2D");
  }
  CHECK(horizon(cs, rep()) == -1); // the whiff is open-ended, so the punish window has no fixed end
}

// overhead / low mixup: stand-block when the overhead comes, crouch-block when the low comes (when + option names)
void mixup() {
  const std::vector<std::vector<std::string>> names = {{"overhead", "low"}};
  const auto cs = conds(R"([
    {"event": "blocked", "attacker": "opponent", "stance": "standing", "from": "option:overhead", "within": [0, 30], "when": {"option": "overhead"}},
    {"event": "blocked", "attacker": "opponent", "stance": "crouching", "from": "mixup:1", "within": [0, 30], "when": {"mixup": 1, "option": 2}}
  ])",
                        names);
  RepInfo r = rep();
  r.mixup_starts = {41};
  r.mixup_names = names;
  r.mixup_chosen = {1};
  {
    const auto g = evaluate(cs, {ev(60, "blocked", OPP, "Overhead", "standing")}, r);
    show("mixup overhead", cs, g);
    CHECK(g.pass && g.results[0].status == Result::Pass && g.results[1].status == Result::Skipped);
  }
  r.mixup_chosen = {2};
  {
    const auto g = evaluate(cs, {ev(52, "hit", OPP, "NmlAtk2B")}, r);
    show("mixup low, got hit", cs, g);
    CHECK(!g.pass && g.results[0].status == Result::Skipped && g.results[1].status == Result::Fail);
  }
  CHECK(horizon(cs, r) == 71);
}

// counter hit, a given hit of a multi-hit move, a non-contact event, and the rep ending early
void details() {
  const auto cs = conds(R"([
    {"event": "hit", "attacker": "you", "counter": true, "from": "takeover", "within": [0, 10]},
    {"event": "hit", "attacker": "you", "hit": 2, "move": "NmlAtk2D"},
    {"event": "jump", "attacker": "you", "from": "takeover", "within": [0, 5], "not": true}
  ])");
  {
    const auto g = evaluate(cs, {ev(35, "hit", YOU, "NmlAtk2D", "", 1, true), ev(45, "hit", YOU, "NmlAtk2D", "", 2)}, rep());
    show("details pass", cs, g);
    CHECK(g.pass);
  }
  {
    const auto g = evaluate(cs, {ev(35, "hit", YOU, "NmlAtk2D", "", 1, false), ev(33, "jump", YOU)}, rep());
    show("details fail", cs, g);
    CHECK(!g.pass && g.results[0].reason == "hit, but not a counter hit" && g.results[1].reason == "got hit 1 of NmlAtk2D, needed hit 2" &&
          g.results[2].reason == "your jump at frame 33 (2f after takeover)");
  }
  {
    const auto g = evaluate(cs, {}, rep(36));
    show("details short rep", cs, g);
    CHECK(g.results[0].reason == "rep ended at frame 36, before the window closed at 41");
    CHECK(g.results[2].status == Result::Pass);
  }
  CHECK(horizon(cs, rep()) == 41);
}

void parseErrors() {
  std::string err;
  conds(R"([{"attacker": "you"}])", {}, &err);
  CHECK(err.find("needs an \"event\"") != std::string::npos);
  err.clear();
  conds(R"([{"event": "hit", "from": "later"}, {"event": "whiff", "name": "later"}])", {}, &err);
  CHECK(err.find("condition 1") != std::string::npos && err.find("earlier condition") != std::string::npos);
  err.clear();
  conds(R"([{"event": "blocked", "stance": "sideways"}])", {}, &err);
  CHECK(err.find("stance") != std::string::npos);
  err.clear();
  conds(R"([{"event": "hit", "within": [10, 2]}])", {}, &err);
  CHECK(err.find("within") != std::string::npos);
  err.clear();
  conds(R"([{"event": "hit", "when": {"option": "low"}}])", {}, &err);
  CHECK(err.find("mixup_names") != std::string::npos);
  err.clear();
  conds(R"([{"event": "hit", "not": true, "name": "x"}])", {}, &err);
  CHECK(err.find("can't be named") != std::string::npos);
  // no list: ungraded
  jsonlite::Value null_value;
  std::vector<Condition> none;
  CHECK(parse(null_value, {}, none, err) && none.empty());
  CHECK(!evaluate(none, {}, rep()).graded);
}

void json() {
  const auto cs = conds(R"([{"event": "hit", "attacker": "opponent", "not": true}, {"event": "dash", "attacker": "you", "when": {"mixup": 1, "option": 2}}])");
  RepInfo r = rep();
  r.mixup_chosen = {1};
  const auto g = evaluate(cs, {}, r);
  const std::string j = toJson(g, cs);
  std::cerr << j << "\n";
  CHECK(j == "\"result\": \"pass\", \"conditions\": [{\"status\": \"pass\", \"frame\": null, \"what\": \"not: opponent's attack hits\", \"reason\": \"\"}, "
             "{\"status\": \"skipped\", \"frame\": null, \"what\": \"your dash\", \"reason\": \"only when mixup 1 picks option 2\"}]");
  CHECK(describe(cs[0]) == "not: opponent's attack hits");
}

} // namespace

int main() {
  blockStanding();
  namedAnchor();
  mixup();
  details();
  parseErrors();
  json();
  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return 1;
  }
  std::cerr << "all grading checks passed\n";
  return 0;
}
