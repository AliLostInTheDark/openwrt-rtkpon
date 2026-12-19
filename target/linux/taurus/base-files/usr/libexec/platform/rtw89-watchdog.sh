#!/bin/sh
# Reload a rtw89 driver after its firmware gave up (SER L2 storm, failed
# restart). A chip that stays dead after the reload needs a DC power cycle.

PATTERN='(rtw89_[0-9a-z]+) [0-9a-f:.]+: (SER: more than [0-9]+ L2 resets|mac init fail)'
MAX_RELOADS=3
STATE=/tmp/rtw89-watchdog.reloads

failures() {
	dmesg | grep -cE "$PATTERN"
}

failed_driver() {
	dmesg | sed -nE "s/.*$PATTERN.*/\1/p" | tail -n 1
}

reload_allowed() {
	local now=$(date +%s)

	touch "$STATE"
	awk -v now="$now" 'now - $1 < 3600' "$STATE" > "$STATE.new"
	mv "$STATE.new" "$STATE"
	[ "$(wc -l < "$STATE")" -lt "$MAX_RELOADS" ] && echo "$now" >> "$STATE"
}

seen=$(failures)
while sleep 10; do
	count=$(failures)
	[ "$count" -gt "$seen" ] || continue
	seen=$count

	drv=$(failed_driver)
	if ! reload_allowed; then
		logger -t rtw89-watchdog -p daemon.crit "$drv failed again, $MAX_RELOADS reloads in the last hour: power cycle the board"
		continue
	fi

	logger -t rtw89-watchdog -p daemon.err "$drv failed, reloading it"
	wifi down
	rmmod "$drv"
	sleep 2
	modprobe "$drv"
	sleep 10
	wifi up
	seen=$(failures)
done
