#!/usr/bin/env bash
# Desk tests: compile situation.cpp + eddie.cpp against stand-in UE4SS headers and run them on Linux or macOS, plus the
# event extractor (events.cpp, no stand-ins needed). Needs clang++ with C++20. Run from anywhere:  tests/desk/run.sh
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
SRC=../../StriveFrameData
mkdir -p out
fail=0
for t in test test2 test3 test4 test5 test6 events_test grading_test; do
  clang++ -std=c++20 -fms-extensions -fdeclspec -w -Istubs -Iextra -I$SRC/include $t.cpp -o out/$t
  if (cd out && ./$t > $t.log 2>&1); then echo "PASS $t"; else echo "FAIL $t (see tests/desk/out/$t.log)"; fail=1; fi
done
exit $fail
