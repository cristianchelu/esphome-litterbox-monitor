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
# box_test runs the real component, with the stand-in for ESPHome of totals_test.
box=$here/../../components
grep -hoE '#include ["<](esphome|esp_|freertos)[^">]*' "$box"/litterbox/*.h "$box"/litterbox/litterbox.cpp \
  "$box"/litterbox_mqtt/*.h "$box"/litterbox_mqtt/*.cpp | sed 's/#include .//' | sort -u | while read -r h; do
  mkdir -p "$tmp/$(dirname "$h")"
  case $h in
    esphome/components/litterbox/*) echo "#include \"$box/litterbox/$(basename "$h")\"" ;;
    esphome/components/mqtt/* | esphome/components/wifi/* | esp_app_desc.h | esp_timer.h) echo '#include "mqtt_stub.h"' ;;
    *) echo '#include "esphome_stub.h"' ;;
  esac > "$tmp/$h"
done
failed=0
for test in "$here"/*_test.cpp; do
  more=
  [ "$(basename "$test")" = box_test.cpp ] && more="$box/litterbox/litterbox.cpp $box/litterbox_mqtt/litterbox_mqtt.cpp -DSA_RING_SAMPLES=4096 -Wno-unused-parameter"
  # shellcheck disable=SC2086
  ${CXX:-c++} -std=c++20 -O1 -Wall -Wextra -Wno-missing-field-initializers -fsanitize=address,undefined \
    -isystem "$ARDUINOJSON" -I "$tmp" -I "$here" -I "$here/../totals_test" -o "$tmp/test" "$test" $more
  echo "$(basename "$test" .cpp):"
  "$tmp/test" || failed=1
done
exit $failed
