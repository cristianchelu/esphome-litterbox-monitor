#!/bin/sh
# Runs components/litterbox/state_analyzer.h on this computer, over made-up visits.
set -e
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${CXX:-c++} -std=c++20 -O1 -Wall -o "$tmp/test" "$here/analyzer_test.cpp"
"$tmp/test"
