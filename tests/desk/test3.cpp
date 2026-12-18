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
int rebuilds = 0;
namespace actionset {
SideState readSide(asw_engine *, int) { return {}; }
CameraState readCamera() { return {}; }
InputHistory readHistory(asw_engine *, int) { return {}; }
bool rebuildable(const SideState &s) { return s.state != "Busy"; }
std::wstring rebuild(const RebuildSpec &) { ++rebuilds; return L""; }
int framesSinceRebuild() { return 0; }
void stopPlayback() {}
}
void save(int base, const char *name) {
  buffer.clear();
  for (int i = 0; i < 60; ++i) { Frame f; f.frame = base + i; f.round = 1; f.timer = 5000;
    f.side[0].chara = 0; f.side[1].chara = 24; f.side[0].state = f.side[1].state = name; buffer.push_back(f); }
  tag.active = true; tag.replay = false; tag.frame = base + 30;
  auto m = finishTag(); std::cerr << std::string(m.begin(), m.end()) << "\n";
}
int main() {
  std::filesystem::remove_all("StriveFrameViewer_library");
  // fake battle: P1 Sol (0), P2 Johnny (24)
  auto put = [](std::vector<uint8_t> &e, size_t off, void *v) { std::memcpy(&e[off], &v, 8); };
  put(engine_mem, 0x8, p1.data()); put(engine_mem, 0x198 + 0x8, p2.data());
  p1[0x4E] = 0; p2[0x4E] = 24;
  save(100, "CmnActStand"); std::this_thread::sleep_for(std::chrono::seconds(1));
  save(300, "CmnActCrouch"); std::this_thread::sleep_for(std::chrono::seconds(1));
  save(500, "CmnActGuard");
  auto list = listMatchup(0, 24); assert(list.size() == 3);
  { std::ofstream(list[1] / "situation.json") << "{\"schema\": 1}"; } // break the middle one
  auto show = [] { auto v = situation::libraryView(); std::wcerr << v.title << L"\n";
    for (size_t i = 0; i < v.rows.size(); ++i) std::wcerr << (int(i) == v.cursor ? L" * " : L"   ") << v.rows[i].text << L"\n";
    std::wcerr << L"   " << v.footer << L"\n"; };
  situation::toggleLibrary(); assert(situation::libraryOpen()); show();
  situation::libraryKeys(false, true, false, false, false); // down onto the broken one
  auto msg = situation::libraryKeys(false, false, false, false, true); std::wcerr << L"select broken: " << msg << L"\n";
  assert(situation::libraryOpen() && rebuilds == 0);
  situation::libraryKeys(false, true, false, false, false); // down to the oldest
  msg = situation::libraryKeys(false, false, false, false, true); std::wcerr << L"select: " << msg << L"\n";
  assert(!situation::libraryOpen() && rebuilds == 1 && situation::active());
  situation::toggleLibrary(); show(); // reopens on the loaded one, marked
  assert(situation::libraryView().cursor == 2 && situation::libraryView().rows[2].loaded);
  situation::libraryKeys(false, true, false, false, false); assert(situation::libraryView().cursor == 0); // wraps
  situation::toggleLibrary(); assert(!situation::libraryOpen());
  // the other side: as Johnny (P2) the same three are listed (neutral situations)
  situation::toggleYouSide(); situation::toggleLibrary(); show();
  assert(library.all.size() == 3 && library.you == 24);
  situation::toggleLibrary();
  situation::toggleYouSide();
  // decks: one with two of the three (in its own order) plus a situation from another matchup; one with none here
  fs::create_directories("StriveFrameViewer_library/decks");
  auto rel = [](const fs::path &p) { return p.lexically_relative(libraryDir() / "situations").generic_string(); };
  { std::ofstream("StriveFrameViewer_library/decks/oki.json") << "{\"name\": \"Oki practice\", \"situations\": [\"" << rel(list[2])
      << "\", \"Ky/Sol/x\", \"" << rel(list[0]) << "\"]}"; }
  { std::ofstream("StriveFrameViewer_library/decks/other.json") << "{\"name\": \"Other\", \"situations\": [\"Ky/Sol/x\"]}"; }
  situation::toggleLibrary(); show();
  assert(library.views.size() == 2); // All + Oki (Other has nothing here)
  situation::libraryKeys(false, false, false, true, false); show();
  assert(situation::libraryView().rows.size() == 2 && library.entries[0].folder == list[2] && library.entries[1].folder == list[0]);
  situation::libraryKeys(false, false, false, true, false); assert(library.view == 0); // wraps to All
  situation::libraryKeys(false, false, true, false, false); assert(library.view == 1); // left wraps to the deck
  situation::toggleLibrary(); situation::toggleLibrary(); assert(library.view == 1); // reopens on the deck
  situation::toggleLibrary();
  // reveal: a mixup in opponent.txt, picked per rep
  { std::ofstream(session.sit.folder / "p2_Johnny.txt", std::ios::trunc) << "configs\\ggst.json\n[4] W3\nstartmix\noption 1\n2+K W3\noption 1\n6+S W3\noption 1\n2+D W3\nendmix\n";
    fs::last_write_time(session.sit.folder / "p2_Johnny.txt", fs::last_write_time(session.sit.folder / "p2_Johnny.txt") + std::chrono::seconds(3)); }
  std::wcerr << situation::reset() << L"\n";
  std::wcerr << situation::toggleReveal() << L"\n";
  auto r = situation::reset(); std::wcerr << r << L"\n"; assert(r.find(L"Last rep mixup 1: option ") != std::wstring::npos && r.find(L" of 3") != std::wstring::npos);
  std::cerr << "library ok\n";
}
