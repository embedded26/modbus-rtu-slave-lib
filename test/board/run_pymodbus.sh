#!/bin/sh
# Starts the emulated board with its serial line on a pseudo-terminal and runs the
# pymodbus master against it. Arguments: Renode, the ELF file.
set -eu

renode=$1
elf=$(realpath "$2")
here=$(dirname "$(realpath "$0")")
work=$(mktemp -d)
line=$work/line

# Renode quits when its input ends, so the input is a pipe that stays open
mkfifo "$work/input"
"$renode" --console --disable-gui --plain -e "\$elf=@$elf
include @$here/modbus_f446re.resc
emulation CreateUartPtyTerminal \"line\" \"$line\" true
connector Connect sysbus.usart1 line
start" >"$work/log" 2>&1 <"$work/input" &
pid=$!
exec 3>"$work/input"
trap 'kill $pid 2>/dev/null || true; rm -rf "$work"' EXIT

tries=0
until [ -e "$line" ] && grep -q 'Machine started' "$work/log"; do
	tries=$((tries + 1))
	if [ $tries -gt 60 ] || ! kill -0 $pid 2>/dev/null; then
		cat "$work/log"
		exit 1
	fi
	sleep 1
done

python3 "$here/../../examples/tools/modbus_master_test.py" "$line" || { cat "$work/log"; exit 1; }
