#include "eddie.h"
#include <fstream>
#include <iostream>
#include <random>
// argv[1] = seed; writes rnd_<seed>.txt and rnd_<seed>.hex (the frames it was made from)
int main(int, char **argv) {
  std::mt19937 rng(std::stoi(argv[1]));
  std::vector<uint16_t> frames;
  const uint16_t dirs[] = {0, 1, 2, 4, 8, 5, 9, 6, 10};
  const uint16_t btns[] = {0x10, 0x20, 0x40, 0x80, 0x100, 0x400, 0x800};
  uint16_t cur = 0;
  while (frames.size() < 600) {
    int r = rng() % 10;
    if (r < 4) cur = (cur & ~0xF) | dirs[rng() % 9];
    else if (r < 8) cur ^= btns[rng() % 7];
    else if (r == 8) cur = 0;
    int len = (rng() % 3 == 0) ? 1 : 1 + rng() % 12;
    for (int i = 0; i < len; ++i) frames.push_back(cur);
  }
  std::ofstream(std::string("rnd_") + argv[1] + ".txt") << eddie::write(frames, {"random test"});
  std::ofstream h(std::string("rnd_") + argv[1] + ".hex");
  for (auto f : frames) h << "0x" << std::hex << f << "\n";
  h << "0x" << std::hex << (frames.back() & 0) << "\n"; // placeholder line for the trailing frame (checked separately)
}
