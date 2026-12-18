#include "eddie.h"
#include <fstream>
#include <iostream>
#include <sstream>
int main(int argc, char **argv) {
  std::ifstream f(argv[1]); std::stringstream ss; ss << f.rdbuf();
  eddie::Script s; std::string err;
  if (!eddie::parse(ss.str(), s, err)) { std::cerr << "error: " << err << "\n"; return 1; }
  for (auto v : eddie::playFirst(s)) std::cout << std::hex << "0x" << v << "\n";
}
