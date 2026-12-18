// Drill grading wired into situations: practise -> p1 -> success and scripts -> p2 -> mixup_names in situation.json, mixup
// anchors from the CPU's script (p2_Johnny.txt),
// the rep kept going until the last window closes, PASS / FAIL in the notice and the result in reps.jsonl.
#include "../../StriveFrameData/src/situation.cpp"
#include "../../StriveFrameData/src/eddie.cpp"
#include "../../StriveFrameData/src/events.cpp"
#include "../../StriveFrameData/src/grading.cpp"
#include <cassert>
#include <iostream>

// event log stand-in that hands the rep scripted events
std::vector<events::Event> scripted;
namespace event_log {
void afterFrame() {}
void reset() {}
void beginRep(int, const std::string &) {}
std::string endRep(std::vector<events::Event> *out) {
  if (out) *out = scripted;
  return "reps/test.jsonl";
}
void discardRep() {}
std::wstring toggleFeed() { return L""; }
bool feedOn() { return false; }
std::vector<std::wstring> feedLines() { return {}; }
} // namespace event_log

static std::vector<uint8_t> engine_mem(0x20000), p1(0x11000), p2(0x11000);
asw_engine *asw_engine::get() { return reinterpret_cast<asw_engine *>(engine_mem.data()); }
asw_state *asw_state::get() { return nullptr; }
GAME_MODE getGameMode() { return GAME_MODE_TRAINING; }
int fake_f = 0;
RebuildSpec last_spec;
namespace actionset {
SideState readSide(asw_engine *, int) { return {}; }
CameraState readCamera() { CameraState c; c.stage_mid = 0; return c; }
InputHistory readHistory(asw_engine *, int) { return {}; }
bool rebuildable(const SideState &s) { return true; }
std::wstring rebuild(const RebuildSpec &spec) { last_spec = spec; fake_f = 0; return L""; }
int framesSinceRebuild() { return fake_f; }
void stopPlayback() {}
} // namespace actionset

std::string say(const std::wstring &w) { return std::string(w.begin(), w.end()); }

Frame mk(int i) {
  Frame f;
  f.frame = 1000 + i;
  f.round = 1;
  f.timer = 5000;
  f.camera.recorded = f.camera.stage_recorded = true;
  for (int s = 0; s < 2; ++s) {
    auto &x = f.side[s];
    x.chara = s ? 24 : 0;
    x.facing = s;
    x.state = s ? "OppState" : "YouState";
    x.action_time = i;
    x.pos_x = s ? 200000 : -200000;
  }
  return f;
}

events::Event ev(int frame, const char *type, int side, const char *move, const char *stance = "") {
  events::Event e;
  e.frame = frame;
  e.type = type;
  e.side = side;
  e.move = move;
  e.stance = stance;
  e.hit = 1;
  return e;
}

int main() {
  std::filesystem::remove_all("StriveFrameViewer_library");
  void *a = p1.data(), *b = p2.data();
  std::memcpy(&engine_mem[0x8], &a, 8);
  std::memcpy(&engine_mem[0x198 + 0x8], &b, 8);
  p1[0x4E] = 0;
  p2[0x4E] = 24;

  // a situation: tag at 10 with no takeover mark, end at 50 -> lead-in 0, length 40, you = P1
  for (int i = 0; i < 51; ++i) buffer.push_back(mk(i));
  you_side = 0;
  tag.active = true;
  tag.replay = false;
  tag.frame = 1010;
  tag.takeover = -1;
  std::cerr << say(finishTag()) << "\n";
  const auto list = listMatchup(0, 24);
  assert(list.size() == 1);
  const fs::path dir = list[0];
  auto touch = [&](const fs::path &p) { fs::last_write_time(p, fs::last_write_time(p) + std::chrono::seconds(2)); };
  // conditions for practising as Sol (P1), mixup names for Johnny's (P2) script
  auto setGrading = [&](const std::string &mixup_names, const std::string &success) {
    jsonlite::Value root;
    std::string e;
    assert(jsonlite::Parser(readText(dir / "situation.json")).parse(root, e));
    assert(jsonlite::Parser(mixup_names).parse(root.obj["scripts"].obj["p2"].obj["mixup_names"], e));
    jsonlite::Value mine;
    mine.type = jsonlite::Value::Type::Object;
    assert(jsonlite::Parser(success).parse(mine.obj["success"], e));
    root.obj["practise"].type = jsonlite::Value::Type::Object;
    root.obj["practise"].obj["p1"] = mine;
    writeText(dir / "situation.json", writeSituationJson(root));
    touch(dir / "situation.json");
  };
  // opponent: 12 fixed frames, then an overhead / low mixup (each 5 frames + Eddienput's release frame)
  std::ofstream(dir / "p2_Johnny.txt", std::ios::trunc)
      << "configs\\ggst.json\n[4] W11\nstartmix\n  option 1\n    6+S W4\n  option 1\n    2+K W4\nendmix\n";
  setGrading(R"([["overhead", "low"]])", R"([
    {"label": "Stand-block the overhead", "event": "blocked", "attacker": "opponent", "stance": "standing", "from": "option:overhead", "within": [0, 70], "when": {"option": "overhead"}},
    {"event": "blocked", "attacker": "opponent", "stance": "crouching", "from": "mixup:1", "within": [0, 70], "when": {"option": "low"}},
    {"event": "hit", "attacker": "opponent", "not": true}
  ])");

  situation::toggleLibrary();
  const std::string loaded = say(situation::libraryKeys(false, false, false, false, true));
  std::cerr << loaded << "\n";
  assert(situation::active() && loaded.find("graded: 3 conditions") != std::string::npos);
  assert(session.sit.success.size() == 3 && session.sit.mixup_names.size() == 1);

  // anchors: the mixup is part 2 of opponent.txt, starting on input frame 12 (11 W + [4] = 12 frames, + release frame)
  const auto info = repInfo();
  std::cerr << "takeover " << info.takeover << " mixup start " << info.mixup_starts.at(0) << " chosen " << info.mixup_chosen.at(0) << "\n";
  assert(info.takeover == 1 && info.mixup_starts.size() == 1);
  const int mix = info.mixup_starts[0];
  assert(mix == session.part_starts.at(1) + 1);
  // the windows (70f after the mixup) run past the situation's 40 frames: the rep waits for them
  assert(session.horizon == mix + 70);
  fake_f = 40 + RESET_GRACE;
  situation::afterFrame(nullptr);
  assert(!reset_due);
  fake_f = mix + 70 + RESET_GRACE;
  situation::afterFrame(nullptr);
  assert(reset_due);
  reset_due = false;

  // play reps until both options have come up, blocking correctly against whichever came
  bool saw[2] = {false, false};
  for (int r = 0; r < 60 && !(saw[0] && saw[1]); ++r) {
    const auto i = repInfo();
    const bool overhead = i.mixup_chosen[0] == 1;
    saw[overhead ? 0 : 1] = true;
    scripted = {ev(i.mixup_starts[0] + 15, "blocked", 1, overhead ? "Overhead" : "NmlAtk2B", overhead ? "standing" : "crouching")};
    fake_f = i.mixup_starts[0] + 70;
    const std::string n = say(situation::reset());
    std::cerr << n << "\n";
    assert(n.find("PASS 2/2") != std::string::npos);
  }
  assert(saw[0] && saw[1]);

  // wrong guess: crouch against the overhead (or stand against the low) and get hit
  {
    const auto i = repInfo();
    const bool overhead = i.mixup_chosen[0] == 1;
    scripted = {ev(i.mixup_starts[0] + 15, "hit", 1, overhead ? "Overhead" : "NmlAtk2B")};
    fake_f = i.mixup_starts[0] + 70;
    const std::string n = say(situation::reset());
    std::cerr << n << "\n";
    assert(n.find("FAIL 0/2") != std::string::npos && n.find("instead of blocking") != std::string::npos);
    if (overhead) assert(n.find("Stand-block the overhead") != std::string::npos);
  }

  // reps.jsonl carries the result and each condition's status
  {
    std::ifstream r("StriveFrameViewer_library/reps.jsonl");
    std::string line, last;
    int graded = 0;
    while (std::getline(r, line)) {
      if (line.find("\"result\"") != std::string::npos) ++graded;
      last = line;
    }
    std::cerr << last << "\n";
    assert(graded >= 3);
    assert(last.find("\"result\": \"fail\"") != std::string::npos && last.find("\"skipped\"") != std::string::npos &&
           last.find("\"events\": \"reps/test.jsonl\"") != std::string::npos);
  }

  // a broken condition stops the file loading, with the reason (F9 keeps playing the previous version)
  {
    std::ifstream f(dir / "situation.json");
    std::stringstream ss;
    ss << f.rdbuf();
    f.close();
    std::string t = ss.str();
    t.replace(t.find("\"stance\": \"standing\""), 20, "\"stance\": \"upright\"");
    std::ofstream(dir / "situation.json", std::ios::trunc) << t;
    touch(dir / "situation.json");
  }
  const std::string m = say(situation::reset());
  std::cerr << m << "\n";
  assert(m.find("success condition 1") != std::string::npos && m.find("stance") != std::string::npos);
  std::cerr << "grading in situations ok\n";
  return 0;
}
