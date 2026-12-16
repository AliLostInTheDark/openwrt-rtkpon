#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Native Linux kernel cpufreq sysfs applier

. /lib/functions.sh

CPUFREQ_DIR="/sys/devices/system/cpu/cpufreq"

write_sysfs() {
	local path="$1" val="$2"
	[ -n "$val" ] && [ -w "$path" ] && printf '%s' "$val" > "$path" 2>/dev/null || true
}

apply_policy() {
	local pdir="$1" gov="$2" min_f="$3" max_f="$4" lock_f="$5"
	local cur_min

	[ -d "$pdir" ] || return 0

	if [ -n "$gov" ]; then
		write_sysfs "$pdir/scaling_governor" "$gov"
	fi

	if [ -n "$lock_f" ]; then
		min_f="$lock_f"
		max_f="$lock_f"
	fi

	cur_min="$(cat "$pdir/scaling_min_freq" 2>/dev/null)"

	# Ordering guarantees min <= max at every write step
	if [ -n "$max_f" ] && [ -n "$cur_min" ] && [ "$max_f" -ge "$cur_min" ] 2>/dev/null; then
		write_sysfs "$pdir/scaling_max_freq" "$max_f"
		[ -n "$min_f" ] && write_sysfs "$pdir/scaling_min_freq" "$min_f"
	else
		[ -n "$min_f" ] && write_sysfs "$pdir/scaling_min_freq" "$min_f"
		[ -n "$max_f" ] && write_sysfs "$pdir/scaling_max_freq" "$max_f"
	fi

	if [ -n "$lock_f" ] && [ "$(cat "$pdir/scaling_governor" 2>/dev/null)" = "userspace" ]; then
		write_sysfs "$pdir/scaling_setspeed" "$lock_f"
	fi
}

apply_per_policy_cb() {
	local sec="$1"
	local gov min_f max_f lock_f

	config_get gov "$sec" governor ""
	config_get min_f "$sec" min_freq ""
	config_get max_f "$sec" max_freq ""
	config_get lock_f "$sec" lock_freq ""

	apply_policy "$CPUFREQ_DIR/$sec" "$gov" "$min_f" "$max_f" "$lock_f"
}

apply_per_cpu_cb() {
	local sec="$1"
	local gov min_f max_f lock_f

	config_get gov "$sec" governor ""
	config_get min_f "$sec" min_freq ""
	config_get max_f "$sec" max_freq ""
	config_get lock_f "$sec" lock_freq ""

	apply_policy "/sys/devices/system/cpu/$sec/cpufreq" "$gov" "$min_f" "$max_f" "$lock_f"
}

main() {
	local enabled boost mode gov min_f max_f lock_f pdir

	[ -d "$CPUFREQ_DIR" ] || return 0

	config_load cpufreq
	config_get_bool enabled main enabled 0
	[ "$enabled" -eq 1 ] || return 0

	config_get boost main boost ""
	if [ -n "$boost" ] && [ -w "$CPUFREQ_DIR/boost" ]; then
		write_sysfs "$CPUFREQ_DIR/boost" "$boost"
	fi

	config_get mode main mode "all"
	if [ "$mode" = "per_cpu" ]; then
		config_foreach apply_per_cpu_cb cpu
	elif [ "$mode" = "per_policy" ]; then
		config_foreach apply_per_policy_cb policy
	else
		config_get gov main governor ""
		config_get min_f main min_freq ""
		config_get max_f main max_freq ""
		config_get lock_f main lock_freq ""

		for pdir in "$CPUFREQ_DIR"/policy*; do
			[ -d "$pdir" ] || continue
			apply_policy "$pdir" "$gov" "$min_f" "$max_f" "$lock_f"
		done
	fi
}

main "$@"
