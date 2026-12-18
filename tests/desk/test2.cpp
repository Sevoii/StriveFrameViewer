#include "../../StriveFrameData/src/situation.cpp"
#include "event_log_stub.h"
#include "../../StriveFrameData/src/eddie.cpp"
#include <cassert>
#include <iostream>
asw_engine *asw_engine::get() { return nullptr; }
asw_state *asw_state::get() { return nullptr; }
GAME_MODE getGameMode() { return GAME_MODE_REPLAY; }
namespace actionset {
SideState readSide(asw_engine *, int) { return {}; }
CameraState readCamera() { return {}; }
InputHistory readHistory(asw_engine *, int) { return {}; }
bool rebuildable(const SideState &s) { return s.state != "Busy"; }
std::wstring rebuild(const RebuildSpec &) { return L""; }
int framesSinceRebuild() { return 0; }
void stopPlayback() {}
}
Frame mk(int frame, int timer, const char *sol, int sol_in, const char *jhn, int jhn_in) {
  Frame f; f.frame = frame; f.round = 1; f.timer = timer;
  f.camera.recorded = f.camera.stage_recorded = true;
  f.side[0].chara = 0; f.side[0].state = sol; f.side[0].input = sol_in;
  f.side[1].chara = 24; f.side[1].state = jhn; f.side[1].input = jhn_in; f.side[1].facing = 1;
  for (int s = 0; s < 2; ++s) {
    auto &h = f.history[s];
    uint16_t cur = uint16_t(f.side[s].input);
    for (int m = 0; m < 3; ++m) { std::memcpy(&h[m*0x7E], &cur, 2); std::memcpy(&h[m*0x7E+2], &cur, 2); uint16_t idx = 3; std::memcpy(&h[m*0x7E+0x7C], &idx, 2); std::memcpy(&h[m*0x7E+4+6], &cur, 2); }
  }
  return f;
}
Loaded loadNewest(int you, int opp) {
  auto list = listMatchup(you, opp); assert(!list.empty());
  Header h; std::string err; assert(readHeader(list[0], h, err));
  Loaded L; if (!loadFile(list[0], L, err, slotFor(h.chara, you, opp, 0))) { std::cerr << err << "\n"; std::abort(); }
  std::vector<int> ch, st; buildRepInputs(L, ch, st); return L;
}
int main() {
  std::filesystem::remove_all("StriveFrameViewer_library");
  // 1. round start, replay: lock (timer frozen 5940) through offset 0, Sol presses C (0x40) at -2..0, 5C from offset 1
  for (int o = -40; o <= 20; ++o) {
    const int timer = o <= 0 ? 5940 : 5940 - o;
    const int sol_in = (o >= -2 && o <= 0) ? 0x40 : 0;
    buffer.push_back(mk(1000 + o, timer, o >= 1 ? "Busy" : "CmnActStand", sol_in, "CmnActStand", 8));
  }
  you_side = 0; tag.active = true; tag.replay = true; tag.frame = 1015;
  { auto m = finishTag(); std::cerr << std::string(m.begin(), m.end()) << "\n"; }
  Loaded L = loadNewest(0, 24);
  std::cerr << "lead_in " << L.lead_in << " first inputs you " << std::hex << L.spec.inputs[0][0] << " " << L.spec.inputs[1][0] << std::dec << "\n";
  assert(L.lead_in == 15);                // start stays at offset 0 (last lock frame)
  assert(L.spec.inputs[0][0] == 0x40);    // C pressed again on offset 1
  assert(L.spec.inputs[1][0] == 0x00);    // released on offset 2, as recorded
  uint16_t pre, cur, last; std::memcpy(&pre, &L.spec.history[0][0], 2); std::memcpy(&cur, &L.spec.history[0][2], 2); std::memcpy(&last, &L.spec.history[0][4+6], 2);
  assert(pre == 0 && cur == 0 && last == 0);
  uint16_t jcur; std::memcpy(&jcur, &L.spec.history[1][2], 2); assert(jcur == 8); // Johnny's held back untouched
  std::cerr << "round-start re-press ok\n";

  // 1b. tag inside the lock (26 frames before the round starts) moves to the last lock frame
  std::filesystem::remove_all("StriveFrameViewer_library");
  tag.active = true; tag.replay = true; tag.frame = 1000 - 26;
  { auto m = finishTag(); std::cerr << std::string(m.begin(), m.end()) << "\n"; }
  L = loadNewest(0, 24);
  std::cerr << L.lead_in << " " << L.length << " " << L.spec.inputs[0][0] << " " << L.spec.inputs[0][1] << "\n";
  assert(L.lead_in == 0 && L.length == 20 && L.spec.inputs[0][0] == 0x40 && L.spec.inputs[1][0] == 0);
  { // Johnny faces left holding screen-right (bit 3): that's his back walk, so it must be labelled "4"
    std::ifstream f(listMatchup(0, 24)[0] / "p2_Johnny.txt"); std::stringstream ss; ss << f.rdbuf();
    std::string t = ss.str(); std::string body = t.substr(t.rfind("#")); body = body.substr(body.find('\n') + 1);
    std::cerr << "johnny script: " << body.substr(0, 30) << "\n"; assert(body.rfind("[4]", 0) == 0); // held back = 4
  }
  std::cerr << "tag inside lock ok\n";

  // 2. mid-round, training: Sol in blockstun (a reaction), presses at frame 2050 (buffered reversal), tag at 2052
  std::filesystem::remove_all("StriveFrameViewer_library");
  buffer.clear();
  for (int f = 2000; f <= 2070; ++f) {
    const int sol_in = (f >= 2050 && f <= 2052) ? 0x40 : 0;
    buffer.push_back(mk(f, 5940, f > 2052 ? "Busy" : "CmnActGuard", sol_in, "CmnActStand", 0));
  }
  tag.active = true; tag.replay = false; tag.frame = 2052;
  { auto m = finishTag(); std::cerr << std::string(m.begin(), m.end()) << "\n"; }
  L = loadNewest(0, 24);
  std::cerr << "lead_in " << L.lead_in << "\n";
  assert(L.lead_in == 3);  // start 2049: the press at 2050 is replayed as a recorded input
  assert(L.spec.inputs[0][0] == 0x40);
  std::cerr << "mid-round move-back ok\n";
}
