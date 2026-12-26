#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p .build/native
python3 tools/generate_target.py --check
"${AERO_CXX:-c++}" -std=c++20 -O1 -g -Wall -Wextra -Werror -pedantic \
  -fsanitize=address,undefined -fno-omit-frame-pointer -Iinclude \
  tests/core_test.cpp src/Il2Cpp.cpp src/Game.cpp src/Visuals.cpp -o .build/native/core_test
.build/native/core_test
python3 -m compileall -q tools
python3 -m unittest discover -s tests -p 'test_*.py' -v
python3 - <<'PY'
from pathlib import Path
import json
c=json.loads(Path('targets/0.27.2.json').read_text())
assert len(c['bones'])==17
assert all(0<=a<len(c['bones']) and 0<=b<len(c['bones']) for a,b in c['edges'])
assert len({x[0] for x in c['methods']})==len(c['methods'])
assert len({x[0] for x in c['fields']})==len(c['fields'])
print('PASS: generated configuration, Python syntax, bone graph and unique binding names')
PY
