#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

/*
  Eddienput playback files (https://github.com/nirgoren/Eddienput), used for every editable input script in a situation
  (decided 13 Dec 2026: the standard notation for scripted Guilty Gear inputs, and the files open in Eddienput too).

  Notation, as Eddienput's own parser reads it (eddiecontroller.py, string_to_frames / process_frame / load_playbacks):
    first line         the config file (configs\ggst.json); skipped
    # ...              comment line
    each token         one frame; inputs on the same frame are joined with +
    W / Wn             an empty frame / n empty frames
    X                  tap X: pressed this frame, released next frame unless pressed again
    [X] / ]X[          hold X / release X
    directions         numpad 1-9; the direction pad is one input, so [2] W10 [6] switches without a release
    buttons            P K S H D, Dash, RC (GGST config symbols); T (taunt) and beep/select/start are accepted and ignored
    macros             5 = ]1[ (release the direction), QCF QCB DP HCF HCB, *236 *214 *623 *421 *426 *624 *6246
                       *236236 *214214, Backdash = 4+Dash (replaced as text, in that order, like Eddienput)
    startmix / option [weight] / endmix   one option is chosen per play, by weight (default 1)
    loop N / endloop   repeat the lines in between N times
  Each part (the lines outside a mixup, or one option) ends with one extra empty frame, as in Eddienput.

  Directions here are relative to the character's facing, as if facing right (6 = forward). That's Eddienput's "P1
  side" mapping, but it follows the character through cross-ups.

  RECFLG bits (checked 13 Dec 2026 against recordings): up 0x1, down 0x2, back 0x4, forward 0x8 (facing-relative),
  P 0x10, K 0x20, S 0x40, H 0x80, D 0x100; Dash 0x400 and RC 0x800 (confirmed in game 13 Dec 2026: a script of
  "W5 Dash W40 RC W40" dashed forward, then Roman Cancelled).
*/
namespace eddie {

struct Move {
  int input;     // a button bit, or -1 for the direction pad
  int value;     // the direction pad: numpad 1-9 (0 = released); buttons: 1
  enum Op { Tap, Press, Release } op;
};
using Frame = std::vector<Move>;

struct Option {
  int weight = 1;
  std::vector<Frame> frames;
};
using Part = std::vector<Option>; // one option: fixed lines; several: a mixup

struct Script {
  std::vector<Part> parts;
};

// false with a message (and the line number where possible) if the text isn't valid Eddienput
bool parse(const std::string &text, Script &out, std::string &error);

// choose an option for each mixup (by weight) and play the result through Eddienput's press/release rules: one
// facing-relative RECFLG per frame. `chosen` gets the option index picked for each part (0 for fixed parts). `starts`,
// if given, gets the output frame each part starts on (-1 for a skipped mixup), for grading anchors.
std::vector<uint16_t> play(const Script &script, std::mt19937 &rng, std::vector<int> &chosen, std::vector<int> *starts = nullptr);

// the same, always taking the first option of each mixup
std::vector<uint16_t> playFirst(const Script &script);

// write per-frame facing-relative RECFLG as an Eddienput file that plays back to exactly the same frames.
// `comments` go after the config line (each line prefixed with "# ").
std::string write(const std::vector<uint16_t> &frames, const std::vector<std::string> &comments);

} // namespace eddie
