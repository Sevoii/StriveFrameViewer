# Tests

These run on Linux or macOS (a cloud workspace is fine), not in the game. In-game behaviour is confirmed by playing.

## desk/

`tests/desk/run.sh` compiles `situation.cpp` and `eddie.cpp` against stand-in UE4SS headers (`stubs/`, `extra/`) and
runs six suites, then the event extractor's and the grading evaluator's. Needs clang++ with C++20. `event_log_stub.h` stands in for the live
event log in the situation suites; `extra/framebar.h` is a copy of the real header and must be kept in step with it.

| Suite | Covers |
| --- | --- |
| test | RLE round trip, capture and tagging, start moved back past a busy move |
| test2 | Round-start lock: buttons held through it, a tag inside it, buffered reversal mid-round |
| test3 | Library: wrong side, decks across matchups, reveal of mixup picks |
| test4 | Takeover key, Eddienput files, drift check cases and stage shift, editing and mixups |
| test5 | Grading in situations: success and mixup_names load, mixup anchors from the CPU's script, the rep waits for the last window, PASS / FAIL notice, results in reps.jsonl, a broken condition refuses to load |
| test6 | Neutral situations: tags save both sides with a neutral name; loading as either character; per-side "then" and conditions; the library lists a matchup in both slot orders; the remembered side; mirror matches; schema 3, 2 and 1 folders convert (or refuse) with edits, decks and reps kept |
| grading_test | Grading evaluator: stance, late and early, hit instead of block, named anchors, overhead/low with `when`, counter hit, hit number, "not" conditions, a rep cut short, parse errors, JSON |
| events_test | Event extractor: blocked standing / crouching, whiff, multi-hit, projectile hit and whiff after the move ended, hit on the attacker's change frame, repeated normal, movement, burst, RC, knockdown, wakeup, counter hit, JSON form |

`load.cpp` is a small loader for checking a real situation folder by hand.

## eddie/

`EDDIENPUT_DIR=<clone of nirgoren/Eddienput> tests/eddie/run.sh [file ...]` plays a script through Eddienput's own
Python (stubbed so it runs headless), the mod's C++ parser and the companion's JavaScript port, and checks all three
give the same per-frame inputs. `writer.cpp` makes random scripts (`./writer <seed>`) for wider checks. Needs clang++,
python3 and node.
