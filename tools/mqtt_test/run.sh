#!/bin/sh
# Runs the messages and commands of components/litterbox_mqtt on this computer.
# Needs ArduinoJson 7, which ESPHome fetches: compile the box once, or point
# ARDUINOJSON at the folder with ArduinoJson.h.
set -e
here=$(cd "$(dirname "$0")" && pwd)
if [ -z "$ARDUINOJSON" ]; then
  found=$(find "$here/../../.esphome" -path '*arduinojson*/src/ArduinoJson.h' 2>/dev/null | head -1)
  [ -n "$found" ] || { echo "No ArduinoJson.h: compile the box once, or set ARDUINOJSON" >&2; exit 1; }
  ARDUINOJSON=$(dirname "$found")
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
failed=0
for test in "$here"/*_test.cpp; do
  ${CXX:-c++} -std=c++20 -O1 -Wall -Wextra -fsanitize=address,undefined -isystem "$ARDUINOJSON" -o "$tmp/test" "$test"
  echo "$(basename "$test" .cpp):"
  "$tmp/test" || failed=1
done
exit $failed
