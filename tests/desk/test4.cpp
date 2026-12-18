#include <thread>
#include "../../StriveFrameData/src/situation.cpp"
#include "event_log_stub.h"
#include "../../StriveFrameData/src/eddie.cpp"
#include <cassert>
#include <iostream>
static std::vector<uint8_t> engine_mem(0x20000), p1(0x11000), p2(0x11000);
asw_engine *asw_engine::get() { return reinterpret_cast<asw_engine *>(engine_mem.data()); }
asw_state *asw_state::get() { return nullptr; }
GAME_MODE getGameMode() { return GAME_MODE_TRAINING; }
// fake live game for the drift check: frames since rebuild and what each loaded side looks like
int fake_f = 0;
std::array<SideState, 2> fake_live;
RebuildSpec last_spec;
namespace actionset {
SideState readSide(asw_engine *, int s) { return fake_live[s]; }
CameraState readCamera() { CameraState c; c.stage_mid = 3200; return c; }
InputHistory readHistory(asw_engine *, int) { return {}; }
bool rebuildable(const SideState &s) { return s.state != "Busy"; }
std::wstring rebuild(const RebuildSpec &spec) { last_spec = spec; fake_f = 0; return L""; }
int framesSinceRebuild() { return fake_f; }
void stopPlayback() {}
}
std::string say(const std::wstring &w) { return std::string(w.begin(), w.end()); }
Frame mk(int i) {
  Frame f; f.frame = 1000 + i; f.round = 1; f.timer = 5000;
  f.camera.recorded = f.camera.stage_recorded = true; f.camera.stage_mid = 1600;
  for (int s = 0; s < 2; ++s) {
    auto &x = f.side[s]; x.chara = s ? 24 : 0; x.facing = s;
    x.state = (i >= 20 && i < 30) ? "Busy" : (s ? "OppState" : "YouState"); x.action_time = i;
    x.pos_x = 1600000 + (s ? 200000 : -200000) + i * 10;
    x.input = s ? ((i == 10 || i == 60) ? 0x18 : 0x8) : (i == 50 ? 0x40 : 0);
  }
  return f;
}
// make the fake game look exactly like recorded frame (offset o from start index st), optionally on another stage
void liveAt(int st, int o, int stage_shift = 0) {
  const Frame &f = buffer[st + o];
  for (int s = 0; s < 2; ++s) { fake_live[s] = f.side[s]; fake_live[s].pos_x += stage_shift * 1000 + (3200 - 1600) * 1000; }
  fake_f = o;
}
int main() {
  std::filesystem::remove_all("StriveFrameViewer_library");
  void *a = p1.data(), *b = p2.data();
  std::memcpy(&engine_mem[0x8], &a, 8); std::memcpy(&engine_mem[0x198 + 0x8], &b, 8); p1[0x4E] = 0; p2[0x4E] = 24;

  // --- 3. takeover key: T at 25 (inside Busy -> start moves back to 19), I at 40, end at 70
  for (int i = 0; i < 71; ++i) buffer.push_back(mk(i));
  you_side = 0;
  tag.active = true; tag.replay = false; tag.frame = 1025; tag.takeover = 1040;
  std::cerr << say(finishTag()) << "\n";
  auto list = listMatchup(0, 24); assert(list.size() == 1);
  Loaded L; std::string err; assert(loadFile(list[0], L, err, 0) || (std::cerr << err << "\n", false));
  std::cerr << "lead_in " << L.lead_in << " length " << L.length << " context " << L.context.size() << "\n";
  assert(L.lead_in == 21 && L.length == 30 && L.context.size() == 52);
  // buttons readable in the Eddienput files
  { auto rd = [&](const char *n) { std::ifstream f(list[0] / n); std::stringstream ss; ss << f.rdbuf(); return ss.str(); };
    const std::string o = rd("p2_Johnny.txt"), r = rd("p1_Sol.txt");
    std::cerr << o << r;
    assert(o.find(" P ") != std::string::npos && r.find("S") != std::string::npos); }
  { std::vector<int> ch, st; buildRepInputs(L, ch, st); }
  assert(L.spec.live_from[0] == 21 && L.spec.live_from[1] == INT_MAX);
  std::cerr << "takeover key ok\n";

  // --- 1. drift check: load the situation through the library and simulate frames
  const int st = 19;
  situation::toggleLibrary(); std::cerr << say(situation::libraryKeys(false, false, false, false, true)) << "\n";
  assert(situation::active() && session.checking);
  auto *E = asw_engine::get();
  // a) matches throughout
  for (int o = 1; o <= 51; ++o) { liveAt(st, o); checkDrift(E); }
  assert(session.drift_frame == -1);
  // b) after the handover (21) you play differently at 25: off script, no drift
  std::cerr << say(situation::reset()) << "\n";
  for (int o = 1; o <= 30; ++o) { liveAt(st, o); if (o >= 25) fake_live[0].state = "Mine"; if (o >= 27) fake_live[1].pos_x += 5; checkDrift(E); }
  assert(session.drift_frame == -1 && !session.checking);
  // c) opponent off by one unit at frame 10, in the lead-in: drift
  std::cerr << say(situation::reset()) << "\n";
  for (int o = 1; o <= 12; ++o) { liveAt(st, o); if (o == 10) fake_live[1].pos_x += 1; checkDrift(E); }
  assert(session.drift_frame == 10); std::cerr << say(situation::statusLine()) << "\n";
  // d) after the handover, you match but the opponent differs at 24: drift
  std::cerr << say(situation::reset()) << "\n";
  for (int o = 1; o <= 30; ++o) { liveAt(st, o); if (o >= 24) fake_live[1].state = "Other"; checkDrift(E); }
  assert(session.drift_frame == 24);
  // stage shift: same moment on another stage still matches
  std::cerr << say(situation::reset()) << "\n";
  for (int o = 1; o <= 30; ++o) { liveAt(st, o); checkDrift(E); }
  assert(session.drift_frame == -1);
  std::cerr << "drift check ok\n";

  // --- 2. editing: opponent.txt is an Eddienput file; F9 reloads it
  const fs::path dir = list[0];
  auto touch = [&](const fs::path &p) { fs::last_write_time(p, fs::last_write_time(p) + std::chrono::seconds(2)); };
  auto writeOpp = [&](const std::string &body) {
    std::ofstream(dir / "p2_Johnny.txt", std::ios::trunc) << "configs\\ggst.json\n# edited\n" << body << "\n";
    touch(dir / "p2_Johnny.txt");
  };
  auto setThen = [&](const std::string &then) {
    std::ifstream f(dir / "situation.json"); std::stringstream ss; ss << f.rdbuf(); f.close();
    std::string t = ss.str(); size_t a = t.find("\"then\": \"", t.find("\"p2\": { \"file\"")); size_t b = t.find('"', a + 9);
    t.replace(a, b + 1 - a, "\"then\": \"" + then + "\"");
    std::ofstream(dir / "situation.json", std::ios::trunc) << t; touch(dir / "situation.json");
  };
  // hold back 4 frames, then 2K for 4 frames, then crouch-block
  writeOpp("[4] W3 [2]+[K] W3 ]K[+5");
  setThen("crouch_block");
  std::cerr << say(situation::reset()) << "\n";
  const auto &sp = last_spec;
  std::cerr << "edit_from " << session.edit_from << " opp[0..12]: ";
  for (int i = 0; i < 13; ++i) std::cerr << std::hex << sp.inputs[i][1] << " "; std::cerr << std::dec << "\n";
  assert(sp.inputs[0][1] == BACK && sp.inputs[4][1] == (DOWN | 0x20) && sp.inputs[8][1] == 0 && sp.inputs[9][1] == 0 && sp.inputs[10][1] == (DOWN | BACK) && sp.inputs[40][1] == (DOWN | BACK));
  assert(session.edit_from == 4); // recorded: back for frames 0-3, then differs
  for (int o = 1; o <= 8; ++o) { liveAt(st, o); if (o >= 5) fake_live[1].state = "Edited"; checkDrift(E); }
  assert(session.drift_frame == -1);
  // a weighted mixup: picked per rep and logged
  writeOpp("[4] W3\nstartmix\n  option 3\n    2+K W5\n  option 1\n    6+S W5\nendmix");
  int counts[2] = {0, 0};
  for (int r = 0; r < 200; ++r) { fake_f = 40; situation::reset(); counts[session.chosen.at(1)]++; }
  std::cerr << "mixup picks " << counts[0] << " / " << counts[1] << "\n";
  assert(counts[0] > 120 && counts[1] > 25);
  assert((last_spec.inputs[5][1] & 0xFF) == (DOWN | 0x20) || (last_spec.inputs[5][1] & 0xFF) == (FWD | 0x40));
  // dummy end behaviour hands the opponent back to the game after the script (+ Eddienput's release frame)
  writeOpp("[4] W7"); setThen("dummy");
  std::cerr << say(situation::reset()) << "\n";
  assert(last_spec.live_from[1] == 9);
  // bad edits: the rep plays the previous version and says why
  writeOpp("[4] W7 X");
  std::string m = say(situation::reset()); std::cerr << m << "\n"; assert(m.find("unknown input \"X\"") != std::string::npos);
  writeOpp("startmix\n  2+K\nendmix");
  m = say(situation::reset()); std::cerr << m << "\n"; assert(m.find("before its first option") != std::string::npos);
  writeOpp("[4] W");
  m = say(situation::reset()); std::cerr << m << "\n"; assert(m.find("W1") != std::string::npos);
  setThen("jump");
  m = say(situation::reset()); std::cerr << m << "\n"; assert(m.find("must be idle") != std::string::npos);
  assert(situation::active());
  std::cerr << "editing ok\n";
  std::ifstream r("StriveFrameViewer_library/reps.jsonl"); std::string line; while (std::getline(r, line)) std::cerr << line << "\n";
  return 0;
}
