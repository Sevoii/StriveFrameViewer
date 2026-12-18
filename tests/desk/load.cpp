#include "../../StriveFrameData/src/situation.cpp"
#include "../../StriveFrameData/src/eddie.cpp"
#include "event_log_stub.h"
#include <iostream>
asw_engine *asw_engine::get() { return nullptr; }
asw_state *asw_state::get() { return nullptr; }
GAME_MODE getGameMode() { return GAME_MODE_TRAINING; }
namespace actionset {
SideState readSide(asw_engine *, int) { return {}; }
CameraState readCamera() { return {}; }
InputHistory readHistory(asw_engine *, int) { return {}; }
bool rebuildable(const SideState &) { return true; }
std::wstring rebuild(const RebuildSpec &) { return L""; }
int framesSinceRebuild() { return 0; }
void stopPlayback() {}
}
// load a situation folder the way the mod does and print what it got:  load <folder> [p1|p2]  (the side you practise)
int main(int argc, char **argv) {
  Loaded L; std::string err;
  const int slot = argc > 2 && std::string(argv[2]) == "p2" ? 1 : 0;
  if (!loadFile(argv[1], L, err, slot)) { std::cout << "ERROR " << err << "\n"; return 1; }
  std::vector<int> ch, st; buildRepInputs(L, ch, st);
  std::cout << "OK name=" << L.name << " then_input=" << L.then_input << " dummy=" << L.then_dummy << " inputs=" << L.spec.inputs.size() << "\n";
}
