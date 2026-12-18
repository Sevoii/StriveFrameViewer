#!/usr/bin/env bash
# Cross-check the Eddienput parser/player: Eddienput's own Python vs the mod's C++ vs the companion's JavaScript.
#   EDDIENPUT_DIR=/path/to/Eddienput-clone tests/eddie/run.sh [script.txt ...]
# Needs clang++ (C++20), python3 and node. Defaults to t1.txt.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
: "${EDDIENPUT_DIR:?set EDDIENPUT_DIR to a clone of https://github.com/nirgoren/Eddienput}"
SRC=../../StriveFrameData
mkdir -p out
clang++ -std=c++20 -I$SRC/include cpp.cpp $SRC/src/eddie.cpp -o out/cpp
fail=0
for f in "${@:-t1.txt}"; do
  python3 ref.py "$f" 2>/dev/null | grep '^0x' > out/py.txt   # Eddienput also prints a "Loaded ..." line
  out/cpp "$f" > out/cpp.txt
  node jscheck.js "$f" play > out/js.txt
  if cmp -s out/py.txt out/cpp.txt && cmp -s out/cpp.txt out/js.txt; then
    echo "PASS $f ($(wc -l < out/cpp.txt) frames identical in Python, C++ and JS)"
  else
    echo "FAIL $f (compare tests/eddie/out/py.txt, cpp.txt, js.txt)"; fail=1
  fi
done
exit $fail
