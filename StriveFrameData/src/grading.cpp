#include "grading.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <format>
#include <map>

namespace grading {

namespace {

const char *const STANCES[] = {"standing", "crouching", "air"};

std::string jsonQuote(const std::string &s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    out += c;
  }
  return out + '"';
}

std::string moveText(const Condition &c) {
  if (!c.move.empty() && c.move != "any") return c.move;
  if (!c.actions.empty()) return c.actions.size() == 1 ? c.actions[0] : c.actions[0] + " (or others)";
  return "";
}

std::string whose(const std::string &attacker) {
  if (attacker == "you") return "your ";
  if (attacker == "opponent") return "opponent's ";
  return "";
}

std::string fromText(const std::string &from) {
  if (from.rfind("option:", 0) == 0) return "option " + from.substr(7);
  if (from.rfind("mixup:", 0) == 0) return "mixup " + from.substr(6);
  return from;
}

int engineSide(const std::string &attacker, int you_side) {
  if (attacker == "you") return you_side;
  if (attacker == "opponent") return 1 - you_side;
  return -1;
}

bool moveMatches(const Condition &c, const std::string &move) {
  if (!c.actions.empty()) return std::find(c.actions.begin(), c.actions.end(), move) != c.actions.end();
  if (c.move.empty() || c.move == "any") return true;
  return c.move == move;
}

// how closely an event matches: by type and side, then the move, then the details
enum Level { None, TypeSide, Move, Full };

struct Mismatch {
  bool stance = false, counter = false, hit = false;
};

Level match(const Condition &c, const events::Event &e, int you_side, Mismatch *why = nullptr) {
  if (e.type != c.event) return None;
  const int side = engineSide(c.attacker, you_side);
  if (side >= 0 && e.side != side) return None;
  if (!moveMatches(c, e.move)) return TypeSide;
  Mismatch m;
  if (c.hit > 0 && e.hit != c.hit) m.hit = true;
  if (c.counter >= 0 && e.counter != (c.counter == 1)) m.counter = true;
  if (!c.stance.empty() && e.stance != c.stance) m.stance = true;
  if (why) *why = m;
  return (m.hit || m.counter || m.stance) ? Move : Full;
}

struct Anchor {
  enum Kind { Frame, Skip, Missing } kind = Frame;
  int frame = 0;
  std::string reason;
};

Anchor resolve(const Condition &c, const RepInfo &rep, const std::map<std::string, int> &named,
               const std::map<std::string, std::string> &named_failed) {
  const std::string &f = c.from;
  if (f.empty() || f == "start") return {Anchor::Frame, 0, ""};
  if (f == "takeover") return {Anchor::Frame, rep.takeover, ""};
  if (f.rfind("mixup:", 0) == 0) {
    const int n = std::atoi(f.c_str() + 6);
    if (n < 1 || n > static_cast<int>(rep.mixup_starts.size())) return {Anchor::Missing, 0, std::format("opponent.txt has no mixup {}", n)};
    if (rep.mixup_starts[n - 1] < 0) return {Anchor::Skip, 0, std::format("mixup {} was skipped", n)};
    return {Anchor::Frame, rep.mixup_starts[n - 1], ""};
  }
  if (f.rfind("option:", 0) == 0) {
    const std::string want = f.substr(7);
    for (size_t m = 0; m < rep.mixup_names.size() && m < rep.mixup_chosen.size(); ++m) {
      const auto &names = rep.mixup_names[m];
      for (size_t o = 0; o < names.size(); ++o) {
        if (names[o] != want) continue;
        if (rep.mixup_chosen[m] != static_cast<int>(o) + 1 || rep.mixup_starts[m] < 0)
          return {Anchor::Skip, 0, std::format("option {} didn't come up", want)};
        return {Anchor::Frame, rep.mixup_starts[m], ""};
      }
    }
    return {Anchor::Missing, 0, std::format("no mixup option is named {}", want)};
  }
  if (auto it = named.find(f); it != named.end()) return {Anchor::Frame, it->second, ""};
  if (auto it = named_failed.find(f); it != named_failed.end()) return {Anchor::Missing, 0, std::format("\"{}\" didn't happen", f)};
  return {Anchor::Missing, 0, std::format("unknown anchor \"{}\"", f)};
}

bool applies(const Condition &c, const RepInfo &rep, std::string &why) {
  if (!c.when_option_name.empty()) {
    for (size_t m = 0; m < rep.mixup_names.size() && m < rep.mixup_chosen.size(); ++m) {
      for (size_t o = 0; o < rep.mixup_names[m].size(); ++o) {
        if (rep.mixup_names[m][o] == c.when_option_name) {
          if (rep.mixup_chosen[m] == static_cast<int>(o) + 1) return true;
          why = std::format("only when {} comes up", c.when_option_name);
          return false;
        }
      }
    }
    why = std::format("no mixup option is named {}", c.when_option_name);
    return false;
  }
  if (c.when_mixup > 0) {
    const int m = c.when_mixup - 1;
    if (m < static_cast<int>(rep.mixup_chosen.size()) && rep.mixup_chosen[m] == c.when_option) return true;
    why = std::format("only when mixup {} picks option {}", c.when_mixup, c.when_option);
    return false;
  }
  return true;
}

} // namespace

std::string describe(const Condition &c) {
  const std::string who = whose(c.attacker), move = moveText(c);
  std::string what;
  if (c.event == "hit") what = who + (move.empty() ? "attack" : move) + " hits";
  else if (c.event == "blocked") what = who + (move.empty() ? "attack" : move) + " blocked";
  else if (c.event == "whiff") what = who + (move.empty() ? "attack" : move) + " whiffs";
  else what = who + c.event + (move.empty() ? "" : " " + move);
  if (!c.stance.empty()) what += " " + c.stance;
  if (c.hit > 0) what += std::format(" (hit {})", c.hit);
  if (c.counter == 1) what += " on counter hit";
  if (c.counter == 0) what += " (not counter hit)";
  if (c.negate) what = "not: " + what;
  if (c.hi >= 0) what += std::format(", {}-{}f after {}", c.lo, c.hi, fromText(c.from));
  else if (c.lo > 0) what += std::format(", from {}f after {}", c.lo, fromText(c.from));
  else if (!c.from.empty() && c.from != "takeover") what += ", after " + fromText(c.from);
  return what;
}

bool parse(const jsonlite::Value &success, const std::vector<std::vector<std::string>> &mixup_names, std::vector<Condition> &out,
           std::string &error) {
  out.clear();
  if (success.type == jsonlite::Value::Type::Null) return true;
  if (!success.isArray()) {
    error = "\"success\" must be a list of conditions";
    return false;
  }
  std::vector<std::string> names;
  for (size_t i = 0; i < success.arr.size(); ++i) {
    const auto &v = success.arr[i];
    auto bad = [&](const std::string &what) {
      error = std::format("success condition {}: {}", i + 1, what);
      return false;
    };
    if (!v.isObject()) return bad("must be an object");
    Condition c;
    c.event = v["event"].asString();
    if (c.event.empty()) return bad("needs an \"event\" (hit, blocked, whiff, ...)");
    c.label = v["label"].asString();
    c.attacker = v["attacker"].asString();
    if (!c.attacker.empty() && c.attacker != "you" && c.attacker != "opponent") return bad("\"attacker\" must be you or opponent");
    c.move = v["move"].asString();
    for (const auto &a : v["actions"].arr) {
      if (!a.isString()) return bad("\"actions\" must be a list of action names");
      c.actions.push_back(a.str);
    }
    c.stance = v["stance"].asString();
    if (!c.stance.empty() && std::find(std::begin(STANCES), std::end(STANCES), c.stance) == std::end(STANCES))
      return bad("\"stance\" must be standing, crouching or air");
    c.hit = static_cast<int>(v["hit"].asInt(0));
    if (v["counter"].type == jsonlite::Value::Type::Bool) c.counter = v["counter"].b ? 1 : 0;
    c.from = v["from"].asString("takeover");
    if (c.from != "start" && c.from != "takeover" && c.from.rfind("mixup:", 0) != 0 && c.from.rfind("option:", 0) != 0 &&
        std::find(names.begin(), names.end(), c.from) == names.end())
      return bad(std::format("\"from\": \"{}\" isn't start, takeover, mixup:N, option:NAME or the name of an earlier condition", c.from));
    if (c.from.rfind("option:", 0) == 0) {
      bool found = false;
      for (const auto &m : mixup_names) found |= std::find(m.begin(), m.end(), c.from.substr(7)) != m.end();
      if (!found) return bad(std::format("no mixup option is named {} (set \"mixup_names\")", c.from.substr(7)));
    }
    const auto &w = v["within"];
    if (w.type != jsonlite::Value::Type::Null) {
      if (!w.isArray() || w.size() != 2 || !w.at(0).isNumber() || !w.at(1).isNumber()) return bad("\"within\" must be [first, last]");
      c.lo = static_cast<int>(w.at(0).integer);
      c.hi = static_cast<int>(w.at(1).integer);
      if (c.lo < 0 || c.hi < c.lo) return bad("\"within\" needs 0 <= first <= last");
    }
    c.negate = v["not"].asBool(false);
    const auto &when = v["when"];
    if (when.isObject()) {
      if (when["option"].isString()) {
        c.when_option_name = when["option"].str;
        bool found = false;
        for (const auto &m : mixup_names) found |= std::find(m.begin(), m.end(), c.when_option_name) != m.end();
        if (!found) return bad(std::format("no mixup option is named {} (set \"mixup_names\")", c.when_option_name));
      } else {
        c.when_mixup = static_cast<int>(when["mixup"].asInt(1));
        c.when_option = static_cast<int>(when["option"].asInt(0));
        if (c.when_mixup < 1 || c.when_option < 1) return bad("\"when\" needs {\"mixup\": N, \"option\": M} (from 1) or {\"option\": \"name\"}");
      }
    } else if (when.type != jsonlite::Value::Type::Null) {
      return bad("\"when\" must be an object");
    }
    c.name = v["name"].asString();
    if (!c.name.empty()) {
      if (c.negate) return bad("a \"not\" condition can't be named: it has no event to count from");
      names.push_back(c.name);
    }
    out.push_back(std::move(c));
  }
  return true;
}

Grade evaluate(const std::vector<Condition> &conds, const std::vector<events::Event> &evs, const RepInfo &rep) {
  Grade g;
  g.graded = !conds.empty();
  std::vector<events::Event> sorted = evs;
  std::stable_sort(sorted.begin(), sorted.end(), [](const events::Event &a, const events::Event &b) { return a.frame < b.frame; });
  std::map<std::string, int> named;
  std::map<std::string, std::string> named_failed;

  for (const auto &c : conds) {
    Result r;
    std::string why;
    if (!applies(c, rep, why)) {
      r.status = Result::Skipped;
      r.reason = why;
      if (!c.name.empty()) named_failed[c.name] = why;
      g.results.push_back(r);
      continue;
    }
    const Anchor a = resolve(c, rep, named, named_failed);
    if (a.kind != Anchor::Frame) {
      r.status = a.kind == Anchor::Skip ? Result::Skipped : Result::Fail;
      r.reason = a.reason;
      if (!c.name.empty()) named_failed[c.name] = a.reason;
      g.results.push_back(r);
      continue;
    }
    const int first = a.frame + c.lo;
    const int last = c.hi >= 0 ? a.frame + c.hi : INT_MAX;
    const bool window_cut = last != INT_MAX && last > rep.frames; // the rep ended before the window closed

    const events::Event *hit = nullptr;
    for (const auto &e : sorted) {
      if (e.frame < first || e.frame > last) continue;
      if (match(c, e, rep.you_side) == Full) {
        hit = &e;
        break;
      }
    }

    if (c.negate) {
      if (hit) {
        r.status = Result::Fail;
        r.frame = hit->frame;
        const bool contact = c.event == "hit" || c.event == "blocked" || c.event == "whiff";
        const std::string what = contact ? (hit->move.empty() ? "attack" : hit->move) + " " + c.event
                                         : c.event + (hit->move.empty() ? "" : " " + hit->move);
        r.reason = std::format("{}{} at frame {} ({}f after {})", whose(c.attacker), what, hit->frame, hit->frame - a.frame, fromText(c.from));
      } else {
        r.status = Result::Pass;
        if (window_cut) r.reason = std::format("rep ended at frame {}, before the window closed at {}", rep.frames, last);
      }
    } else if (hit) {
      r.status = Result::Pass;
      r.frame = hit->frame;
      r.reason = std::format("frame {} ({}f after {})", hit->frame, hit->frame - a.frame, fromText(c.from));
      if (!c.name.empty()) named[c.name] = hit->frame;
    } else {
      r.status = Result::Fail;
      // explain the nearest miss: right move but wrong details, right move outside the window, another move instead
      const events::Event *details = nullptr, *outside = nullptr, *other = nullptr, *swapped = nullptr;
      // hit when a block was wanted, or blocked when a hit was wanted
      if (c.event == "hit" || c.event == "blocked") {
        Condition flip = c;
        flip.event = c.event == "hit" ? "blocked" : "hit";
        flip.stance.clear();
        flip.counter = -1;
        for (const auto &e : sorted) {
          if (e.frame >= first && e.frame <= last && match(flip, e, rep.you_side) == Full) {
            swapped = &e;
            break;
          }
        }
      }
      Mismatch mm;
      int best_gap = INT_MAX;
      for (const auto &e : sorted) {
        Mismatch m;
        const Level l = match(c, e, rep.you_side, &m);
        const bool in = e.frame >= first && e.frame <= last;
        if (l == Move && in && !details) {
          details = &e;
          mm = m;
        } else if (l == Full && !in) {
          const int gap = e.frame < first ? first - e.frame : e.frame - last;
          if (gap < best_gap) {
            best_gap = gap;
            outside = &e;
          }
        } else if (l == TypeSide && in && !other) {
          other = &e;
        }
      }
      if (swapped && !details) {
        r.frame = swapped->frame;
        r.reason = c.event == "blocked" ? std::format("got hit by {} instead of blocking", swapped->move.empty() ? "it" : swapped->move)
                                        : std::format("{} was blocked", swapped->move.empty() ? "it" : swapped->move);
      } else if (details) {
        r.frame = details->frame;
        if (mm.stance) r.reason = std::format("{} {}, needed {}", c.event, details->stance.empty() ? "(stance unknown)" : details->stance, c.stance);
        else if (mm.counter) r.reason = c.counter == 1 ? "hit, but not a counter hit" : "hit was a counter hit";
        else r.reason = std::format("got hit {} of {}, needed hit {}", details->hit, details->move, c.hit);
      } else if (outside) {
        r.frame = outside->frame;
        r.reason = outside->frame < first ? std::format("{} {}f before the window opened", c.event, first - outside->frame)
                                          : std::format("{} {}f after the window closed", c.event, outside->frame - last);
      } else if (other) {
        r.frame = other->frame;
        r.reason = std::format("{} with {} instead of {}", c.event, other->move.empty() ? "something else" : other->move, moveText(c));
      } else if (window_cut) {
        r.reason = std::format("rep ended at frame {}, before the window closed at {}", rep.frames, last);
      } else {
        r.reason = c.hi >= 0 ? std::format("didn't happen in frames {}-{}", first, last) : "didn't happen";
      }
      if (!c.name.empty()) named_failed[c.name] = r.reason;
    }
    g.results.push_back(r);
  }

  for (size_t i = 0; i < g.results.size(); ++i) {
    if (g.results[i].status == Result::Fail) {
      g.pass = false;
      if (g.first_fail < 0) g.first_fail = static_cast<int>(i);
    }
  }
  return g;
}

int horizon(const std::vector<Condition> &conds, const RepInfo &rep) {
  int out = -1;
  std::map<std::string, int> reach; // the latest frame a named condition's event can be on
  for (const auto &c : conds) {
    int anchor = -1;
    const std::string &f = c.from;
    if (f.empty() || f == "start") anchor = 0;
    else if (f == "takeover") anchor = rep.takeover;
    else if (f.rfind("mixup:", 0) == 0) {
      const int n = std::atoi(f.c_str() + 6);
      if (n >= 1 && n <= static_cast<int>(rep.mixup_starts.size())) anchor = rep.mixup_starts[n - 1];
    } else if (f.rfind("option:", 0) == 0) {
      const std::string want = f.substr(7);
      for (size_t m = 0; m < rep.mixup_names.size() && m < rep.mixup_starts.size(); ++m) {
        for (const auto &n : rep.mixup_names[m]) {
          if (n == want) anchor = std::max(anchor, rep.mixup_starts[m]);
        }
      }
    } else if (auto it = reach.find(f); it != reach.end()) {
      anchor = it->second;
    }
    const int end = (anchor >= 0 && c.hi >= 0) ? anchor + c.hi : -1;
    if (!c.name.empty() && end >= 0) reach[c.name] = end;
    out = std::max(out, end);
  }
  return out;
}

std::string toJson(const Grade &g, const std::vector<Condition> &conds) {
  if (!g.graded) return "";
  std::string out = std::format("\"result\": \"{}\", \"conditions\": [", g.pass ? "pass" : "fail");
  for (size_t i = 0; i < g.results.size(); ++i) {
    const auto &r = g.results[i];
    const char *status = r.status == Result::Pass ? "pass" : r.status == Result::Fail ? "fail" : "skipped";
    const std::string what = i < conds.size() ? (conds[i].label.empty() ? describe(conds[i]) : conds[i].label) : "";
    out += std::format("{}{{\"status\": \"{}\", \"frame\": {}, \"what\": {}, \"reason\": {}}}", i ? ", " : "", status,
                       r.frame >= 0 ? std::to_string(r.frame) : std::string("null"), jsonQuote(what), jsonQuote(r.reason));
  }
  return out + "]";
}

} // namespace grading
