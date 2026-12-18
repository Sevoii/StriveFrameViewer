// Neutral situations (schema 4): a tag saves both characters as P1 / P2; either can be practised. Loading from each
// side, settings per CPU script and conditions per character, the library listing a matchup in both slot orders,
// mirror matches, the remembered side, and converting schema 3 and 2 situations (files, folder, decks, reps.jsonl).
#include "../../StriveFrameData/src/situation.cpp"
#include "../../StriveFrameData/src/eddie.cpp"
#include "event_log_stub.h"
#include <cassert>
#include <iostream>

static std::vector<uint8_t> engine_mem(0x20000), p1(0x11000), p2(0x11000);
asw_engine *asw_engine::get() { return reinterpret_cast<asw_engine *>(engine_mem.data()); }
asw_state *asw_state::get() { return nullptr; }
GAME_MODE game_mode = GAME_MODE_REPLAY;
GAME_MODE getGameMode() { return game_mode; }
int fake_f = 0;
RebuildSpec last_spec;
namespace actionset {
SideState readSide(asw_engine *, int) { return {}; }
CameraState readCamera() { CameraState c; c.stage_mid = 0; return c; }
InputHistory readHistory(asw_engine *, int) { return {}; }
bool rebuildable(const SideState &) { return true; }
std::wstring rebuild(const RebuildSpec &spec) { last_spec = spec; fake_f = 0; return L""; }
int framesSinceRebuild() { return fake_f; }
void stopPlayback() {}
} // namespace actionset

std::string say(const std::wstring &w) { return std::string(w.begin(), w.end()); }

// loaded characters: P1 and P2 slots in the "game"
void setP(int c0, int c1) {
  void *a = p1.data(), *b = p2.data();
  std::memcpy(&engine_mem[0x8], &a, 8);
  std::memcpy(&engine_mem[0x198 + 0x8], &b, 8);
  p1[0x4E] = static_cast<uint8_t>(c0);
  p2[0x4E] = static_cast<uint8_t>(c1);
}

// a replay frame: P1 chara c0 (holds forward, taps S), P2 chara c1 (holds forward, taps P); different HP to tell apart
Frame mk(int i, int c0, int c1) {
  Frame f;
  f.frame = 1000 + i;
  f.round = 2;
  f.timer = 5940 - 600 - i; // 10 s into the round
  f.camera.recorded = f.camera.stage_recorded = true;
  for (int s = 0; s < 2; ++s) {
    auto &x = f.side[s];
    x.chara = s ? c1 : c0;
    x.facing = s;
    x.state = s ? (i >= 20 && i < 30 ? "P2Move" : "CmnActStand") : (i >= 25 ? "P1Move" : "CmnActStand");
    x.action_time = i;
    x.hp = s ? 300 : 400;
    x.pos_x = s ? 200000 : -200000;
    x.input = s ? (i % 7 == 0 ? 0x10 : 0x4) : (i % 5 == 0 ? 0x40 : 0x8);
  }
  return f;
}

fs::path tagOne(int c0, int c1) {
  buffer.clear();
  for (int i = 0; i < 61; ++i) buffer.push_back(mk(i, c0, c1));
  tag.active = true;
  tag.replay = true;
  tag.frame = 1010;
  tag.takeover = 1020;
  std::cerr << say(finishTag()) << "\n";
  return listMatchup(c0, c1).at(0);
}

jsonlite::Value json(const fs::path &dir) {
  jsonlite::Value v;
  std::string e;
  assert(jsonlite::Parser(readText(dir / "situation.json")).parse(v, e));
  return v;
}

void put(const fs::path &dir, jsonlite::Value &root) { writeText(dir / "situation.json", writeSituationJson(root)); }

jsonlite::Value parse(const std::string &text) {
  jsonlite::Value v;
  std::string e;
  assert(jsonlite::Parser(text).parse(v, e));
  return v;
}

std::vector<uint16_t> played(const fs::path &p) {
  eddie::Script s;
  std::string e;
  assert(eddie::parse(readText(p), s, e));
  return eddie::playFirst(s);
}

int main() {
  std::filesystem::remove_all("StriveFrameViewer_library");
  std::string err;

  // ---- 1. a tag is neutral: P1 Sol vs P2 Johnny, one script each, a name that doesn't depend on who you are
  const fs::path dir = tagOne(0, 24);
  assert(dir.parent_path().filename() == "Johnny" && dir.parent_path().parent_path().filename() == "Sol");
  assert(fs::exists(dir / "p1_Sol.txt") && fs::exists(dir / "p2_Johnny.txt") && !fs::exists(dir / "opponent.txt"));
  jsonlite::Value root = json(dir);
  std::cerr << "name: " << root["name"].asString() << "\n";
  assert(root["schema"].asInt() == 4 && root["name"].asString() == "Sol vs Johnny - round 2, 0:10");
  assert(root["characters"]["p1"].asInt() == 0 && root["characters"]["p2"].asInt() == 24);
  assert(root["scripts"]["p1"]["file"].asString() == "p1_Sol.txt" && root["scripts"]["p2"]["then"].asString() == "idle");
  assert(readText(dir / "context.csv").rfind("offset,game_frame,timer,p1_state", 0) == 0);

  // ---- 2. loading from either side
  Loaded as_sol, as_johnny;
  assert(loadFile(dir, as_sol, err, 0) && loadFile(dir, as_johnny, err, 1));
  const auto rec_p1 = played(dir / "p1_Sol.txt"), rec_p2 = played(dir / "p2_Johnny.txt");
  assert(as_sol.you_chara == 0 && as_sol.opp_chara == 24 && as_johnny.you_chara == 24 && as_johnny.opp_chara == 0);
  assert(as_sol.lead_in == as_johnny.lead_in && as_sol.length == as_johnny.length && as_sol.name == as_johnny.name);
  // as Sol: Johnny's script is the CPU, Sol's opening is the lead-in; as Johnny the other way round
  assert(eddie::playFirst(as_sol.opp_script) == rec_p2 && eddie::playFirst(as_johnny.opp_script) == rec_p1);
  assert(as_sol.lead == std::vector<uint16_t>(rec_p1.begin(), rec_p1.begin() + as_sol.lead_in));
  assert(as_johnny.lead == std::vector<uint16_t>(rec_p2.begin(), rec_p2.begin() + as_johnny.lead_in));
  assert(as_sol.reference.size() >= static_cast<size_t>(as_sol.length));
  assert(as_sol.spec.side[0].hp == 400 && as_sol.spec.side[1].hp == 300 && as_johnny.spec.side[0].hp == 300 && as_johnny.spec.side[1].hp == 400);
  assert(as_sol.rec_you == as_johnny.rec_opp && as_sol.rec_opp == as_johnny.rec_you);
  assert(as_sol.context.size() == as_johnny.context.size() && as_sol.context[0][0] == as_johnny.context[0][1]);
  assert(as_johnny.context[25][0].state == "P2Move" || as_johnny.context[1][0].state == "CmnActStand");
  std::cerr << "both sides load\n";

  // ---- 3. settings per CPU script, conditions per character you practise as
  root.obj["scripts"].obj["p2"].obj["then"] = jsonlite::string("block");
  root.obj["scripts"].obj["p2"].obj["mixup_names"] = parse(R"([["a", "b"]])");
  root.obj["practise"] = parse(R"({"p1": {"success": [{"event": "blocked", "attacker": "opponent"}]},
                                    "p2": {"success": [{"event": "hit", "attacker": "you"}, {"event": "dash", "attacker": "you"}]}})");
  put(dir, root);
  assert(loadFile(dir, as_sol, err, 0) && loadFile(dir, as_johnny, err, 1));
  assert(as_sol.then_input == BACK && as_johnny.then_input == 0); // Johnny as CPU blocks; Sol as CPU idles
  assert(as_sol.mixup_names.size() == 1 && as_johnny.mixup_names.empty());
  assert(as_sol.success.size() == 1 && as_sol.success[0].event == "blocked");
  assert(as_johnny.success.size() == 2 && as_johnny.success[1].event == "dash");
  // a condition naming Johnny's mixup option only parses for the side that faces that script
  root.obj["practise"].obj["p2"] = parse(R"({"success": [{"event": "hit", "when": {"option": "a"}}]})");
  put(dir, root);
  assert(!loadFile(dir, as_johnny, err, 1) && err.find("no mixup option is named a") != std::string::npos);
  root.obj["practise"].obj["p2"] = parse(R"({"success": [{"event": "hit", "attacker": "you"}, {"event": "dash", "attacker": "you"}]})");
  put(dir, root);
  std::cerr << "per-side settings ok\n";

  // ---- 4. in training: the library lists the matchup whichever slots the characters are in, unlabelled; Enter
  // loads it as your character; reps.jsonl says which side you played
  game_mode = GAME_MODE_TRAINING;
  for (const auto &[c0, c1, side, want_slot] : {std::tuple{0, 24, 1, 1}, std::tuple{24, 0, 0, 1}, std::tuple{24, 0, 1, 0}}) {
    situation::stop();
    setP(c0, c1);
    you_side = side;
    you_side_chosen = true;
    situation::toggleLibrary();
    assert(library.entries.size() == 1);
    const std::string row = say(situation::libraryView().rows[0].text);
    assert(row.find("Sol vs Johnny - round 2, 0:10") != std::string::npos && row.find("saved as") == std::string::npos);
    const std::string n = say(situation::libraryKeys(false, false, false, false, true));
    std::cerr << "P1 " << charaFolder(c0) << " P2 " << charaFolder(c1) << ", you P" << side + 1 << ": " << n << "\n";
    assert(situation::active() && session.sit.you_slot == want_slot && session.sit.you_chara == (want_slot ? 24 : 0));
    assert(last_spec.map0 == side);
    fake_f = 5;
    situation::close();
  }
  {
    const std::string reps = readText(libraryDir() / "reps.jsonl");
    assert(reps.find("\"as\": \"p2\"") != std::string::npos && reps.find("\"as\": \"p1\"") != std::string::npos);
  }
  // the library starts on the side of the character practised last, unless Y was pressed
  situation::stop();
  assert(practiseAs().at(0) == 0); // the last load was as Sol
  setP(24, 0);
  you_side = 0;
  situation::toggleLibrary();
  assert(you_side == 1 && library.you == 0);
  situation::toggleLibrary();
  // Y while the library is open lists it from the other side
  situation::toggleLibrary();
  situation::toggleYouSide();
  assert(library.open && library.you == 24 && library.entries.size() == 1);
  situation::toggleLibrary();
  std::cerr << "library from both sides ok\n";

  // ---- 5. a mirror match: one folder; the side you're on picks which Johnny you are
  const fs::path mirror_dir = tagOne(24, 24);
  assert(fs::exists(mirror_dir / "p1_Johnny.txt") && fs::exists(mirror_dir / "p2_Johnny.txt"));
  situation::stop();
  setP(24, 24);
  you_side = 1;
  you_side_chosen = true;
  situation::toggleLibrary();
  assert(library.entries.size() == 1);
  situation::libraryKeys(false, false, false, false, true);
  assert(session.sit.you_slot == 1 && session.sit.spec.side[0].hp == 300);
  situation::close();
  std::cerr << "mirror ok\n";

  // ---- 6. converting a schema 3 situation: saved as Johnny (P2) against Sol, in situations/Johnny/Sol/
  std::filesystem::remove_all("StriveFrameViewer_library");
  buffer.clear();
  for (int i = 0; i < 61; ++i) buffer.push_back(mk(i, 0, 24));
  const int lead_in = 16, length = 40, start = 4;
  std::vector<uint16_t> sol_in, johnny_in;
  for (int j = start + 1; j <= start + lead_in + length; ++j) {
    sol_in.push_back(static_cast<uint16_t>(buffer[j].side[0].input));
    johnny_in.push_back(mirror(static_cast<uint16_t>(buffer[j].side[1].input)));
  }
  const fs::path old = libraryDir() / "situations" / "Johnny" / "Sol" / "20261215_120000_abc123";
  fs::create_directories(old);
  const Frame s0 = buffer[start]; // a copy: stop() clears the buffer
  writeText(old / "situation.json",
            std::string("{\n  \"schema\": 3,\n  \"id\": \"abc123\",\n  \"name\": \"Johnny vs Sol - CmnActStand (round 2)\",\n  \"notes\": \"keep me\",\n") +
                "  \"tags\": [\"oki\"],\n  \"created\": \"2026-12-15T12:00:00\",\n  \"game_build\": \"ragna-83527752\",\n  \"mod_version\": \"0.1.0\",\n" +
                "  \"characters\": { \"you\": 24, \"opponent\": 0 },\n  \"captured_slot\": { \"you\": \"p2\" },\n  \"length_frames\": 40,\n" +
                "  \"start\": { \"method\": \"semantic\", \"frames_before_tag\": 16, \"stage_relative\": true, \"camera\": {\"center\": 0, \"left\": 0, \"right\": 0},\n" +
                "    \"you\": " + sideJson(s0.side[1], 0, "    ") + ",\n    \"opponent\": " + sideJson(s0.side[0], 0, "    ") + ",\n" +
                "    \"input_history\": { \"you\": \"" + historyHex(s0.history[1]) + "\", \"opponent\": \"" + historyHex(s0.history[0]) + "\" },\n" +
                "    \"pressed_again\": { \"you\": \"0x0000\", \"opponent\": \"0x0040\" } },\n" +
                "  \"source\": { \"kind\": \"replay\", \"round\": 2, \"game_frame\": 1020, \"stage_mid\": 0 },\n" +
                "  \"reset\": { \"mode\": \"auto\", \"after_frames\": 40 },\n" +
                "  \"opponent\": { \"script\": \"opponent.txt\", \"then\": \"block\" },\n" +
                "  \"you\": { \"lead_in\": \"you_lead_in.txt\", \"reference\": \"you_reference.txt\" },\n" +
                "  \"mixup_names\": [[\"high\", \"low\"]],\n" +
                "  \"success\": [{\"event\": \"blocked\", \"attacker\": \"opponent\", \"when\": {\"option\": \"low\"}}],\n" +
                "  \"as_recorded\": { \"you\": " + rleJson(johnny_in) + ", \"opponent\": " + rleJson(sol_in) + " }\n}\n");
  const std::string edited_opp = "configs\\ggst.json\n# Opponent (Sol), edited\n[6] W10\nstartmix\n option 1\n  5+S W3\n option 1\n  2+K W3\nendmix\n";
  writeText(old / "opponent.txt", edited_opp);
  writeText(old / "you_lead_in.txt", eddie::write(std::vector<uint16_t>(johnny_in.begin(), johnny_in.begin() + lead_in), {"lead"}));
  writeText(old / "you_reference.txt", eddie::write(std::vector<uint16_t>(johnny_in.begin() + lead_in, johnny_in.end()), {"reference"}));
  {
    std::string ctx = "offset,game_frame,timer,you_state,you_action_time,you_pos_x,you_pos_y,opp_state,opp_action_time,opp_pos_x,opp_pos_y\n";
    for (int o = 0; o <= lead_in + length; ++o) {
      const Frame &fr = buffer[start + o];
      ctx += std::format("{},{},{},{},{},{},{},{},{},{},{}\n", o, fr.frame, fr.timer, fr.side[1].state, fr.side[1].action_time, fr.side[1].pos_x,
                         fr.side[1].pos_y, fr.side[0].state, fr.side[0].action_time, fr.side[0].pos_x, fr.side[0].pos_y);
    }
    writeText(old / "context.csv", ctx);
  }
  fs::create_directories(libraryDir() / "decks");
  writeText(libraryDir() / "decks" / "d.json", "{\"name\": \"Johnny oki\", \"situations\": [\"Johnny/Sol/20261215_120000_abc123\", \"Ky/Sol/x\"]}\n");
  writeText(libraryDir() / "reps.jsonl", "{\"time\": \"t\", \"situation\": \"abc123\", \"path\": \"Johnny/Sol/20261215_120000_abc123\", \"frames\": 9}\n"
                                         "{\"time\": \"t\", \"situation\": \"other\", \"path\": \"Ky/Sol/x\", \"frames\": 9}\n");

  // opening the library (as Johnny on P2) converts and lists it
  situation::stop();
  setP(0, 24);
  you_side = 1;
  you_side_chosen = true;
  situation::toggleLibrary();
  const std::string conv = say(situation::pollNotice());
  std::cerr << conv << "\n";
  assert(conv.find("Converted 1 situation") != std::string::npos);
  const fs::path moved = libraryDir() / "situations" / "Sol" / "Johnny" / "20261215_120000_abc123";
  assert(!fs::exists(old) && fs::exists(moved) && library.entries.size() == 1 && library.entries[0].error.empty());
  assert(!fs::exists(moved / "opponent.txt") && !fs::exists(moved / "you_lead_in.txt") && !fs::exists(moved / "you_reference.txt"));
  // Sol's script is the old opponent script, edits and all; Johnny's is the lead-in and reference joined
  assert(readText(moved / "p1_Sol.txt") == edited_opp);
  const auto johnny_now = played(moved / "p2_Johnny.txt");
  assert(std::equal(johnny_in.begin(), johnny_in.end(), johnny_now.begin()));
  jsonlite::Value m = json(moved);
  std::cerr << "converted name: " << m["name"].asString() << "\n";
  assert(m["schema"].asInt() == 4 && m["name"].asString() == "Sol vs Johnny - round 2, 0:10" && m["notes"].asString() == "keep me");
  assert(m["characters"]["p1"].asInt() == 0 && m["characters"]["p2"].asInt() == 24 && m["captured_slot"].type == jsonlite::Value::Type::Null);
  assert(m["scripts"]["p1"]["then"].asString() == "block" && m["scripts"]["p1"]["mixup_names"].size() == 1);
  assert(m["practise"]["p2"]["success"].size() == 1 && m["practise"]["p1"].type == jsonlite::Value::Type::Null);
  assert(m["start"]["p2"]["hp"].asInt() == 300 && m["start"]["pressed_again"]["p1"].asString() == "0x0040");
  assert(m["as_recorded"]["p2"].size() && m["start"]["you"].type == jsonlite::Value::Type::Null);
  assert(readText(moved / "context.csv").rfind("offset,game_frame,timer,p2_state", 0) == 0);
  // decks and reps follow it
  assert(readText(libraryDir() / "decks" / "d.json").find("Sol/Johnny/20261215_120000_abc123") != std::string::npos);
  const std::string reps = readText(libraryDir() / "reps.jsonl");
  assert(reps.find("\"path\": \"Sol/Johnny/20261215_120000_abc123\", \"as\": \"p2\"") != std::string::npos &&
         reps.find("\"path\": \"Ky/Sol/x\", \"frames\"") != std::string::npos);
  // it plays as before from Johnny's side: same lead-in, the edited Sol script with its mixup, the low condition
  situation::libraryKeys(false, false, false, false, true);
  assert(session.sit.you_slot == 1 && session.sit.lead == std::vector<uint16_t>(johnny_in.begin(), johnny_in.begin() + lead_in));
  assert(session.sit.opp_script.parts.size() == 2 && session.sit.then_input == BACK && session.sit.success.size() == 1);
  assert(session.sit.context.size() == static_cast<size_t>(lead_in + length + 1) && session.sit.context[0][0].state == s0.side[1].state && session.sit.context[0][0].pos_x == s0.side[1].pos_x);
  situation::close();
  // and from Sol's side too, with nothing to grade
  situation::stop();
  you_side = 0;
  you_side_chosen = true;
  situation::toggleLibrary();
  situation::libraryKeys(false, false, false, false, true);
  assert(session.sit.you_slot == 0 && session.sit.success.empty() && session.sit.then_input == 0);
  const auto sol_now = played(moved / "p1_Sol.txt");
  assert(session.sit.lead == std::vector<uint16_t>(sol_now.begin(), sol_now.begin() + lead_in));
  situation::close();
  std::cerr << "schema 3 conversion ok\n";

  // ---- 7. converting a schema 2 situation (inputs inline), saved as Sol (P1): stays in Sol/Johnny
  const fs::path old2 = libraryDir() / "situations" / "Sol" / "Johnny" / "20261213_090000_def456";
  fs::create_directories(old2);
  writeText(old2 / "situation.json",
            std::string("{\"schema\": 2, \"id\": \"def456\", \"name\": \"My name\", \"created\": \"2026-12-13T09:00:00\", ") +
                "\"characters\": {\"you\": 0, \"opponent\": 24}, \"captured_slot\": {\"you\": \"p1\"}, \"length_frames\": 3, " +
                "\"start\": {\"frames_before_tag\": 2, \"you\": " + sideJson(s0.side[0], 0, "") + ", \"opponent\": " + sideJson(s0.side[1], 0, "") + "}, " +
                "\"source\": {\"kind\": \"training\", \"round\": 1}, " +
                "\"opponent\": {\"options\": [{\"name\": \"As played\", \"then\": \"crouch_block\", \"inputs\": [[5, \"4\", \"\"]]}]}, " +
                "\"you\": {\"lead_in\": [[2, \"6\", \"\"]], \"reference\": [[3, \"5\", \"S\"]]}}\n");
  situation::stop();
  you_side = 0;
  you_side_chosen = true;
  situation::toggleLibrary();
  assert(library.entries.size() == 2);
  Loaded l2;
  assert(loadFile(old2, l2, err, 0));
  // as Sol: Johnny is the CPU and keeps the old opponent's "then" (crouch-block); as Johnny, Sol as the CPU idles
  assert(l2.name == "My name" && l2.then_input == (DOWN | BACK) && eddie::playFirst(l2.opp_script).at(4) == BACK && l2.lead == std::vector<uint16_t>(2, FWD));
  Loaded l2b;
  assert(loadFile(old2, l2b, err, 1) && l2b.then_input == 0);
  assert(json(old2)["start"]["input_history"].type == jsonlite::Value::Type::Null && !json(old2)["start"].obj.count("input_history"));
  situation::toggleLibrary();
  std::cerr << "schema 2 conversion ok\n";

  // a schema 1 file can't be converted: listed with the reason
  const fs::path old1 = libraryDir() / "situations" / "Sol" / "Johnny" / "20261212_000000_000001";
  fs::create_directories(old1);
  writeText(old1 / "situation.json", "{\"schema\": 1}");
  situation::toggleLibrary();
  bool found = false;
  for (const auto &e : library.entries) found |= e.folder == old1 && e.error.find("too old") != std::string::npos;
  assert(found);
  situation::toggleLibrary();

  std::cerr << "neutral situations ok\n";
  return 0;
}
