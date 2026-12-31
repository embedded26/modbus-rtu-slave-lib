#!/bin/sh
# Runs a compiled sketch on a simulated Arduino Uno and checks it with pymodbus.
# Needs libsimavr-dev, libelf-dev and examples/tools/requirements.txt.
#   test/arduino/run_uno.sh arduino_rtu_slave.ino.elf
set -eu
here=$(dirname "$0")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c99 -Wall -Wextra -O2 "$here/uno_pty.c" -o "$work/uno" -lsimavr -lelf -lutil
"$work/uno" "$1" > "$work/out" &
uno=$!
for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q '^/dev/' "$work/out" && break
    sleep 0.2
done
result=0
python3 "$here/check_sketch.py" "$(grep '^/dev/' "$work/out")" || result=1
wait "$uno" || result=1
exit "$result"
