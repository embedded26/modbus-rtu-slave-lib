#!/bin/sh
# Starts the Modbus TCP firmware on the emulated board, connects its serial line to a network
# interface of this PC and tests it from there. Arguments: Renode, the ELF file. Needs root.
set -eu

renode=$1
elf=$(realpath "$2")
here=$(dirname "$(realpath "$0")")
tools=$here/../../examples/tools
work=$(mktemp -d)
bridge=

if [ "$(id -u)" != 0 ]; then
	echo "This test creates a network interface, so it needs root: make tcp-board && sudo make test-tcp-board"
	exit 1
fi

mkfifo "$work/input"
"$renode" --console --disable-gui --plain -e "\$elf=@$elf
include @$here/modbus_tcp_f446re.resc
emulation CreateUartPtyTerminal \"line\" \"$work/line\" true
connector Connect sysbus.usart2 line
start" >"$work/log" 2>&1 <"$work/input" &
pid=$!
exec 3>"$work/input"
trap 'kill $pid $bridge 2>/dev/null || true; rm -rf "$work"' EXIT

fail() {
	echo "FAILED: $1"
	cat "$work/log"
	exit 1
}

wait_for() { # text, file
	tries=0
	until grep -q "$1" "$2"; do
		tries=$((tries + 1))
		[ $tries -le 120 ] || fail "no '$1'"
		sleep 0.5
	done
}

wait_for 'Machine started' "$work/log"

echo "== packets arrive without a gap"
python3 "$here/tcp_checks.py" flood "$work/line" || fail "flood"
! grep -q 'Watchdog reset' "$work/log" || fail "the watchdog has reset the device"

python3 "$tools/slip_bridge.py" "$work/line" >"$work/bridge" 2>&1 &
bridge=$!
wait_for SLIP_BRIDGE_READY "$work/bridge"

echo "== ping"
ping -c 5 -i 0.3 -W 2 192.168.7.2 || fail "ping"

echo "== pymodbus master"
python3 "$tools/modbus_master_test.py" 192.168.7.2:502 || fail "pymodbus master"

echo "== four clients at full speed"
python3 "$here/tcp_checks.py" load 4 || fail "load"

echo "== noise on the line during requests"
python3 "$here/tcp_checks.py" load 6 >"$work/noise" &
load=$!
for byte in 0x00 0x45 0xDB 0xFF 0xC0 0x55 0xDB 0x45 0x13 0xC0; do
	echo "sysbus.usart2 WriteChar $byte" >&3
	sleep 0.4
done
wait $load || { cat "$work/noise"; fail "load with noise"; }
cat "$work/noise"

echo "== the program hangs, and the watchdog starts it again"
before=$(python3 "$here/tcp_checks.py" uptime)
address=$(arm-none-eabi-nm "$elf" | sed -n 's/ T stop_on_error$//p')
echo "pause" >&3
echo "sysbus.cpu PC 0x$address" >&3
echo "start" >&3
wait_for 'Watchdog reset' "$work/log"
sleep 2
after=$(python3 "$here/tcp_checks.py" uptime) || fail "no answer after the watchdog reset"
echo "device time before: $before s, after: $after s"
[ "$after" -lt "$before" ] || fail "the device was not reset"

echo "RESULT: ALL CHECKS PASSED"
