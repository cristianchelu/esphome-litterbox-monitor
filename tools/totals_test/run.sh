#!/bin/sh
# Runs components/litterbox on this computer. VERBOSE=1 shows its log.
set -e
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Every ESPHome and ESP-IDF header it includes is the one stub.
grep -hoE '#include ["<](esphome|esp_|freertos)[^">]*' "$here"/../../components/litterbox/*.h \
  "$here"/../../components/litterbox/litterbox.cpp | sed 's/#include .//' | sort -u | while read -r h; do
  mkdir -p "$tmp/$(dirname "$h")"
  echo '#include "esphome_stub.h"' > "$tmp/$h"
done
failed=0
# The ring as on the chip: longer visits need the journal.
for test in "$here"/*_test.cpp; do
  ${CXX:-c++} -std=c++20 -O1 -Wall -DSA_RING_SAMPLES=4096 -I "$tmp" -I "$here" -o "$tmp/test" "$test" \
    "$here/../../components/litterbox/litterbox.cpp"
  echo "$(basename "$test" .cpp):"
  "$tmp/test" || failed=1
done
exit $failed
