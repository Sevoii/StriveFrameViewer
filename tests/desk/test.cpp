#include "../../StriveFrameData/src/situation.cpp"
#include "event_log_stub.h"
#include "../../StriveFrameData/src/eddie.cpp"
#include <cassert>
#include <iostream>
// stubs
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
int main() {
  // RLE round trip incl. odd directions
  std::vector<uint16_t> v = {0, 0, 4, 4, 4, 0x45, 0xC, 0x3, 0x40, 0x40, 1, 9, 0xFFF0};
  std::string j = rleJson(v);
  jsonlite::Value val; std::string err;
  assert(jsonlite::Parser(j).parse(val, err));
  std::vector<uint16_t> back; assert(parseRle(val, back, err)); assert(back == v);
  std::cout << "rle ok: " << j << "\n";

  // fake capture: 100 frames, P1 Potemkin(5) busy until frame 1040, tag at 1060, end at 1099
  for (int i = 0; i < 100; ++i) {
    Frame f; f.frame = 1000 + i; f.round = 2;
    f.camera.recorded = f.camera.stage_recorded = true; f.camera.stage_mid = 3200; f.camera.center = 3100 + i; f.camera.left = f.camera.center - 640; f.camera.right = f.camera.center + 640;
    for (int s = 0; s < 2; ++s) {
      auto &x = f.side[s];
      x.chara = s ? 24 : 5; x.state = (i >= 40 && i < 65) ? "Busy" : (s ? "CmnActStand" : "CmnActFDownLoop");
      x.action_time = i; x.pos_x = 3200000 + (s ? 300000 : -300000) + i; x.pos_y = 0; x.facing = (i > 70 && s == 0) ? 1 : s; // P1 turns at 71
      x.hp = 300 - i; x.tension = 5000; x.burst = 15000; x.risc = 1234; x.has_flags = x.has_enable = true; x.enable_flag = 0xA0013146; x.flags = {1,2,3,4,5};
      static const int dirs[9] = {0, 1, 2, 4, 8, 5, 9, 6, 10}; x.input = dirs[(i * 7 + s * 3) % 9] | ((i % 5 == 0 && i >= 45) ? 0x40 : 0);
      for (size_t b = 0; b < f.history[s].size(); ++b) f.history[s][b] = uint8_t(b + s + i);
    }
    buffer.push_back(f);
  }
  you_side = 1; // practise as Johnny
  tag.active = true; tag.frame = 1060; tag.replay = true;
  // finishTag uses buffer.back() as the end
  std::wstring msg = finishTag();
  std::wcout << msg << L"\n";
  auto list = listMatchup(24, 5); assert(list.size() == 1);
  // neutral: saved as P1 Potemkin vs P2 Johnny; practising as Johnny is slot 1
  assert(list[0].parent_path().filename() == "Johnny" && list[0].parent_path().parent_path().filename() == "Potemkin");
  Loaded L; assert(loadFile(list[0], L, err, 1) || (std::cerr << err << "\n", false));
  { std::vector<int> ch, st; buildRepInputs(L, ch, st); }
  // start should be frame 1040 (index 40) -> lead_in 20, length 39
  std::cout << L.lead_in << " " << L.length << "\n"; assert(L.lead_in == 21 && L.length == 39);
  assert(L.spec.side[0].chara == 24 && L.spec.side[1].chara == 5);
  const Frame &s0 = buffer[39];
  assert(L.spec.side[0].pos_x == s0.side[1].pos_x - 3200000);
  assert(L.spec.side[1].hp == s0.side[0].hp && L.spec.side[1].state == "CmnActFDownLoop");
  assert(L.spec.side[1].enable_flag == 0xA0013146 && L.spec.side[1].flags[4] == 5);
  assert(L.spec.history[0] == s0.history[1] && L.spec.history[1] == s0.history[0]);
  assert(L.spec.camera.center == s0.camera.center - 3200);
  // inputs: convert back to absolute with the previous frame's facing and compare with the capture
  assert(L.spec.inputs.size() >= 60);
  for (size_t i = 0; i < 60; ++i) {
    const Frame &prev = buffer[39 + i], &cur = buffer[40 + i];
    for (int k = 0; k < 2; ++k) {
      const int s = k == 0 ? 1 : 0;
      uint16_t f = L.spec.inputs[i][k];
      if (prev.side[s].facing) f = mirror(f);
      if (f != uint16_t(cur.side[s].input)) { std::cerr << "mismatch at " << i << " side " << k << "\n"; return 1; }
    }
  }
  assert(L.spec.live_from[0] == 21 && L.spec.live_from[1] == INT_MAX && L.spec.inputs_relative);
  std::cout << "situation round trip ok\n";

  // refusal: tag inside busy span with no rebuildable frame
  buffer.clear();
  for (int i = 0; i < 400; ++i) { Frame f; f.frame = i; f.round = 1; f.side[0].state = f.side[1].state = "Busy"; buffer.push_back(f); }
  tag.active = true; tag.frame = 390;
  std::wcout << finishTag() << L"\n";
}
