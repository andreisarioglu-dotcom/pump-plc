#!/bin/bash
# Parser tests on the Mac (no board needed):  tools/host_tests/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT="${TMPDIR:-/tmp}/pump_plc_test_parse"
c++ -std=c++17 -Wall -Wno-misleading-indentation -o "$OUT" tools/host_tests/test_parse.cpp src/text_parse.cpp
"$OUT"
