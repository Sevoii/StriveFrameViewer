#include "eddie.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <set>
#include <sstream>

namespace eddie {
namespace {

constexpr uint16_t UP = 0x1, DOWN = 0x2, BACK = 0x4, FWD = 0x8;
constexpr int DPAD = -1;

struct Button {
  const char *symbol;
  uint16_t bit;
};
// writing order; the GGST config's symbols
constexpr Button BUTTONS[] = {{"P", 0x10}, {"K", 0x20}, {"S", 0x40}, {"H", 0x80}, {"D", 0x100}, {"Dash", 0x400}, {"RC", 0x800}};
// accepted and ignored: no RECFLG bit known (taunt) or not an input at all
const std::set<std::string> IGNORED = {"T", "beep", "beep1", "beep2", "beep3", "select", "start"};

// configs/ggst.json "Macros", in file order (Eddienput replaces them as text, in this order)
const std::vector<std::pair<std::string, std::string>> MACROS = {
    {"5", "]1["},          {"QCF", "2 3 6"},       {"QCB", "2 1 4"},         {"DP", "6 2 3"},
    {"HCF", "4 1 2 3 6"},  {"HCB", "6 3 2 1 4"},   {"*236", "2 3 6"},        {"*214", "2 1 4"},
    {"*623", "6 2 3"},     {"*421", "4 2 1"},      {"*426", "4 1 2 3 6"},    {"*624", "6 3 2 1 4"},
    {"*6246", "6 3 2 1 4 6"}, {"*236236", "2 3 6 2 3 6"}, {"*214214", "2 1 4 2 1 4"}, {"SELECT", "select"},
    {"START", "start"},    {"BEEP", "beep"},       {"Backdash", "4+Dash"}};

uint16_t dirBits(int pad) {
  static const uint16_t bits[10] = {0, DOWN | BACK, DOWN, DOWN | FWD, BACK, 0, FWD, UP | BACK, UP, UP | FWD};
  return (pad >= 1 && pad <= 9) ? bits[pad] : 0;
}

// numpad for a direction, or -1 if no stick can make it (up+down, back+forward)
int padOf(uint16_t flags) {
  for (int pad = 1; pad <= 9; ++pad) {
    if (dirBits(pad) == (flags & 0xF)) return pad;
  }
  return -1;
}

std::vector<std::string> splitWs(const std::string &s) {
  std::vector<std::string> out;
  std::istringstream in(s);
  std::string t;
  while (in >> t) out.push_back(t);
  return out;
}

std::string trim(const std::string &s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

void replaceAll(std::string &s, const std::string &from, const std::string &to) {
  for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size()) s.replace(pos, from.size(), to);
}

// Eddienput's string_to_frames
bool toFrames(const std::string &sequence, std::vector<Frame> &out, std::string &error) {
  std::string s = sequence;
  if (trim(s).empty()) s = "W1";
  std::vector<std::string> expanded;
  for (const auto &token : splitWs(s)) {
    if (token[0] != 'W') {
      expanded.push_back(token);
    } else if (token.size() == 1) {
      error = "bare \"W\": write W1 (Eddienput only accepts W followed by a number)";
      return false;
    } else {
      int n = 0;
      try {
        size_t used = 0;
        n = std::stoi(token.substr(1), &used);
        if (used != token.size() - 1 || n < 0) throw 0;
      } catch (...) {
        error = "bad wait \"" + token + "\" (use W or W<frames>)";
        return false;
      }
      expanded.insert(expanded.end(), static_cast<size_t>(n), "W");
    }
  }
  std::string joined;
  for (const auto &t : expanded) joined += (joined.empty() ? "" : " ") + t;
  for (const auto &[from, to] : MACROS) replaceAll(joined, from, to);

  for (const auto &token : splitWs(joined)) {
    Frame frame;
    std::vector<std::string> splits;
    {
      std::string cur;
      for (char c : token) {
        if (c == '+') {
          splits.push_back(cur);
          cur.clear();
        } else cur += c;
      }
      splits.push_back(cur);
    }
    size_t i = 0;
    while (i < splits.size()) {
      std::string command = splits[i++];
      if (!command.empty() && command.front() == '[') {
        while (command.back() != ']') {
          if (i >= splits.size()) {
            error = "\"[\" without \"]\" in \"" + token + "\"";
            return false;
          }
          command += "+" + splits[i++];
        }
      } else if (!command.empty() && command.front() == ']') {
        while (command.back() != '[') {
          if (i >= splits.size()) {
            error = "\"]\" without \"[\" in \"" + token + "\"";
            return false;
          }
          command += "+" + splits[i++];
        }
      }
      Move::Op op = Move::Tap;
      if (!command.empty() && command.front() == '[') {
        op = Move::Press;
        command = command.substr(1, command.size() - 2);
      } else if (!command.empty() && command.front() == ']') {
        op = Move::Release;
        command = command.substr(1, command.size() - 2);
      }
      std::string button;
      std::vector<std::string> buttons;
      for (char c : command + "+") {
        if (c == '+') {
          buttons.push_back(button);
          button.clear();
        } else button += c;
      }
      for (const auto &b : buttons) {
        if (b.empty()) {
          error = "empty input in \"" + token + "\"";
          return false;
        }
        if (b[0] == 'W' || IGNORED.count(b)) continue;
        if (b.size() == 1 && b[0] >= '1' && b[0] <= '9') {
          frame.push_back({DPAD, b[0] - '0', op});
          continue;
        }
        bool found = false;
        for (const auto &x : BUTTONS) {
          if (b == x.symbol) {
            frame.push_back({x.bit, 1, op});
            found = true;
          }
        }
        if (!found) {
          error = "unknown input \"" + b + "\" in \"" + token + "\" (directions 1-9, buttons P K S H D Dash RC)";
          return false;
        }
      }
    }
    out.push_back(std::move(frame));
  }
  out.emplace_back(); // Eddienput ends every part with an empty frame
  return true;
}

// Eddienput's process_frame, applied to a running state
struct State {
  int pad = 0;
  uint16_t buttons = 0;
  bool release_pad = false;
  uint16_t release_buttons = 0;

  uint16_t step(const Frame &frame) {
    bool press_pad = false;
    uint16_t press_buttons = 0;
    for (const auto &m : frame) {
      if (m.op == Move::Release) continue;
      if (m.input == DPAD) press_pad = true;
      else press_buttons |= static_cast<uint16_t>(m.input);
    }
    if (release_pad && !press_pad) {
      pad = 0;
      release_pad = false;
    }
    const uint16_t drop = release_buttons & ~press_buttons;
    buttons &= ~drop;
    release_buttons &= ~drop;
    for (const auto &m : frame) {
      if (m.input == DPAD) {
        if (m.op == Move::Release) pad = 0;
        else pad = m.value;
        if (m.op == Move::Tap) release_pad = true;
        if (m.op == Move::Press) release_pad = false;
      } else {
        const auto bit = static_cast<uint16_t>(m.input);
        if (m.op == Move::Release) buttons &= ~bit;
        else buttons |= bit;
        if (m.op == Move::Tap) release_buttons |= bit;
        if (m.op == Move::Press) release_buttons &= ~bit;
      }
    }
    return static_cast<uint16_t>(dirBits(pad) | buttons);
  }
};

} // namespace

bool parse(const std::string &text, Script &out, std::string &error) {
  out = Script{};
  std::vector<std::string> lines;
  {
    std::string cur;
    for (char c : text) {
      if (c == '\n') {
        lines.push_back(cur);
        cur.clear();
      } else if (c != '\r') cur += c;
    }
    lines.push_back(cur);
  }
  // the first line names the config file (Eddienput always skips it); only skip it here if it looks like one
  size_t first = (!lines.empty() && trim(lines[0]).size() > 5 && trim(lines[0]).ends_with(".json")) ? 1 : 0;

  // load_playbacks: build the text of each part / option, replaying loops
  struct Text {
    int weight = 1;
    std::string text;
    size_t line = 0;
  };
  std::vector<std::vector<Text>> parts; // Eddienput's sequences[i][j]
  size_t i = 0;
  int j = 0;
  bool in_mix = false, in_loop = false;
  int loop_count = 0, loop_done = 0;
  size_t loop_line = 0;
  auto fail = [&](size_t n, const std::string &what) {
    error = std::format("line {}: {}", n + 1, what);
    return false;
  };
  for (size_t n = first; n < lines.size(); ++n) {
    const std::string line = trim(lines[n]);
    if (line.empty() || line[0] == '#') continue;
    if (line.rfind("loop", 0) == 0) {
      if (in_loop) return fail(n, "loop inside a loop (not supported)");
      const auto t = splitWs(line);
      int count = 0;
      try {
        count = t.size() == 2 ? std::stoi(t[1]) : 0;
      } catch (...) {
      }
      if (count <= 0) return fail(n, "loop needs a positive count: loop <N>");
      in_loop = true;
      loop_count = count;
      loop_done = 1;
      loop_line = n;
    } else if (line.rfind("endloop", 0) == 0) {
      if (!in_loop) return fail(n, "endloop without loop");
      if (loop_done < loop_count) {
        ++loop_done;
        n = loop_line; // continue with the line after "loop"
        continue;
      }
      in_loop = false;
    } else if (line.rfind("startmix", 0) == 0) {
      if (in_mix) return fail(n, "startmix inside a mixup (not supported)");
      in_mix = true;
      if (i < parts.size()) ++i;
      j = -1;
      parts.emplace_back();
    } else if (line.rfind("option", 0) == 0) {
      if (!in_mix) return fail(n, "option outside startmix / endmix");
      int weight = 1;
      const auto t = splitWs(line);
      if (t.size() >= 2) {
        try {
          weight = std::stoi(t[1]);
        } catch (...) {
          return fail(n, "option weight must be a number");
        }
        if (weight < 0) return fail(n, "option weight can't be negative");
      }
      parts[i].push_back({weight, "", n});
      ++j;
    } else if (line.rfind("endmix", 0) == 0) {
      if (!in_mix) return fail(n, "endmix without startmix");
      if (parts[i].empty()) return fail(n, "mixup without options");
      in_mix = false;
      ++i;
      j = 0;
    } else {
      if (in_mix && j < 0) return fail(n, "inputs inside a mixup before its first option");
      if (parts.size() == i) parts.push_back({{1, "", SIZE_MAX}});
      parts[i][j].text += " " + line;
    }
  }
  if (in_mix) return fail(lines.size() - 1, "startmix without endmix");
  if (in_loop) return fail(lines.size() - 1, "loop without endloop");

  for (auto &part : parts) {
    Part p;
    for (auto &t : part) {
      Option o;
      o.weight = t.weight;
      std::string e;
      if (!toFrames(t.text, o.frames, e)) {
        error = t.line == SIZE_MAX ? e : std::format("option on line {}: {}", t.line + 1, e);
        return false;
      }
      p.push_back(std::move(o));
    }
    out.parts.push_back(std::move(p));
  }
  return true;
}

std::vector<uint16_t> play(const Script &script, std::mt19937 &rng, std::vector<int> &chosen, std::vector<int> *starts) {
  std::vector<uint16_t> out;
  State state;
  chosen.clear();
  if (starts) starts->clear();
  for (const auto &part : script.parts) {
    int pick = 0;
    if (part.size() > 1) {
      int total = 0;
      for (const auto &o : part) total += o.weight;
      if (total == 0) { // all weights 0: Eddienput skips the mixup
        chosen.push_back(-1);
        if (starts) starts->push_back(-1);
        continue;
      }
      int r = std::uniform_int_distribution<int>(0, total - 1)(rng);
      for (pick = 0; pick < static_cast<int>(part.size()); ++pick) {
        r -= part[pick].weight;
        if (r < 0) break;
      }
    }
    chosen.push_back(pick);
    if (starts) starts->push_back(static_cast<int>(out.size()));
    for (const auto &frame : part[pick].frames) out.push_back(state.step(frame));
  }
  return out;
}

std::vector<uint16_t> playFirst(const Script &script) {
  std::vector<uint16_t> out;
  State state;
  for (const auto &part : script.parts) {
    if (part.empty()) continue;
    for (const auto &frame : part[0].frames) out.push_back(state.step(frame));
  }
  return out;
}

std::string write(const std::vector<uint16_t> &frames, const std::vector<std::string> &comments) {
  std::string out = "configs\\ggst.json\n";
  for (const auto &c : comments) out += "# " + c + "\n";

  std::vector<std::string> tokens;
  int held_pad = 0;         // held with [d]
  uint16_t held_buttons = 0; // held with [X]
  std::vector<size_t> odd_dirs, odd_bits;
  auto runLength = [&](size_t k, auto same) {
    size_t n = 0;
    while (k + n < frames.size() && same(frames[k + n])) ++n;
    return n;
  };
  for (size_t k = 0; k < frames.size(); ++k) {
    const uint16_t f = frames[k];
    std::vector<std::string> parts;
    int pad = padOf(f);
    if (pad < 0) {
      odd_dirs.push_back(k);
      pad = 5;
    }
    if (pad == 5) {
      if (held_pad) parts.push_back("5"); // macro for ]1[: release the direction
      held_pad = 0;
    } else if (pad != held_pad) {
      const size_t run = runLength(k, [&](uint16_t x) { return padOf(x) == pad; });
      if (run == 1) {
        parts.push_back(std::to_string(pad)); // tap: released next frame unless pressed again
        held_pad = 0;
      } else {
        parts.push_back("[" + std::to_string(pad) + "]");
        held_pad = pad;
      }
    }
    for (const auto &b : BUTTONS) {
      const bool down = f & b.bit;
      if (down && !(held_buttons & b.bit)) {
        const size_t run = runLength(k, [&](uint16_t x) { return (x & b.bit) != 0; });
        if (run == 1) {
          parts.push_back(b.symbol);
        } else {
          parts.push_back(std::string("[") + b.symbol + "]");
          held_buttons |= b.bit;
        }
      } else if (!down && (held_buttons & b.bit)) {
        parts.push_back(std::string("]") + b.symbol + "[");
        held_buttons &= ~b.bit;
      }
    }
    uint16_t known = 0xF;
    for (const auto &b : BUTTONS) known |= b.bit;
    if (f & ~known) odd_bits.push_back(k);
    std::string token;
    for (const auto &p : parts) token += (token.empty() ? "" : "+") + p;
    tokens.push_back(token.empty() ? "W" : token);
  }
  // runs of empty frames as Wn, 16 tokens per line
  std::vector<std::string> packed;
  for (size_t i = 0; i < tokens.size();) {
    if (tokens[i] != "W") {
      packed.push_back(tokens[i++]);
      continue;
    }
    size_t n = 0;
    while (i + n < tokens.size() && tokens[i + n] == "W") ++n;
    packed.push_back("W" + std::to_string(n)); // Eddienput's validator wants W<n>, never a bare W
    i += n;
  }
  if (!odd_dirs.empty()) out += std::format("# {} frame(s) held up+down or back+forward at once; written as neutral\n", odd_dirs.size());
  if (!odd_bits.empty()) out += std::format("# {} frame(s) had input bits with no symbol (e.g. taunt); left out\n", odd_bits.size());
  for (size_t i = 0; i < packed.size(); ++i) {
    out += packed[i];
    out += (i + 1 == packed.size() || (i + 1) % 16 == 0) ? "\n" : " ";
  }
  return out;
}

} // namespace eddie
