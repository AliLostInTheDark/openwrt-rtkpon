#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Native CPU, CoreMark, ARMv8 Crypto/NEON, and stress-ng benchmark runner

cores="$(grep -c '^processor' /proc/cpuinfo 2>/dev/null || echo 1)"
[ "$cores" -lt 1 ] && cores=1

RESULT=/tmp/cpufreq-bench.json
LOCK=/var/lock/cpufreq-bench.lock

json_escape() {
	awk 'BEGIN{RS="\0"} {
		gsub(/\\/, "\\\\")
		gsub(/"/, "\\\"")
		gsub(/\r/, "")
		gsub(/\n/, "\\\\n")
		gsub(/\t/, "\\\\t")
		printf "%s", $0
	}'
}

read_cpu_mhz() {
	local f
	f="$(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq 2>/dev/null)"
	if [ -n "$f" ] && [ "$f" -gt 0 ] 2>/dev/null; then
		awk -v k="$f" 'BEGIN { printf "%.0f", k / 1000.0 }'
	else
		printf '0'
	fi
}

read_cpu_temp() {
	local z t
	for z in /sys/class/thermal/thermal_zone*; do
		[ -d "$z" ] || continue
		case "$(cat "$z/type" 2>/dev/null)" in
			*cpu*|*CPU*)
				t="$(cat "$z/temp" 2>/dev/null)"
				[ -n "$t" ] && awk -v v="$t" 'BEGIN { printf "%.1f", v / 1000.0 }' && return
				;;
		esac
	done
	printf 'null'
}

cmd_status() {
	local has_cm=0 has_ssl=0 has_sng=0
	command -v coremark >/dev/null 2>&1 && has_cm=1
	command -v openssl >/dev/null 2>&1 && has_ssl=1
	command -v stress-ng >/dev/null 2>&1 && has_sng=1
	printf '{"cores":%d,"freq_mhz":%s,"temp_c":%s,"tools":{"coremark":%s,"openssl":%s,"stress_ng":%s}}\n' \
		"$cores" "$(read_cpu_mhz)" "$(read_cpu_temp)" \
		"$([ $has_cm -eq 1 ] && echo true || echo false)" \
		"$([ $has_ssl -eq 1 ] && echo true || echo false)" \
		"$([ $has_sng -eq 1 ] && echo true || echo false)"
}

cmd_install() {
	local req="${1:-all}" pkgs=""
	case "$req" in
		stress-ng) pkgs="stress-ng" ;;
		coremark)  pkgs="coremark" ;;
		openssl)   pkgs="openssl-util" ;;
		all)
			command -v coremark >/dev/null 2>&1 || pkgs="$pkgs coremark"
			command -v openssl >/dev/null 2>&1 || pkgs="$pkgs openssl-util"
			command -v stress-ng >/dev/null 2>&1 || pkgs="$pkgs stress-ng"
			;;
		*)
			printf '{"ok":false,"offline":false,"message":"Unsupported package target."}\n'
			return 0
			;;
	esac

	pkgs="$(echo "$pkgs" | awk '{$1=$1; print}')"
	if [ -z "$pkgs" ]; then
		printf '{"ok":true,"offline":false,"message":"All benchmark packages are already installed."}\n'
		return 0
	fi

	if ! ping -c 1 -W 3 1.1.1.1 >/dev/null 2>&1 && \
	   ! ping -c 1 -W 3 8.8.8.8 >/dev/null 2>&1; then
		printf '{"ok":false,"offline":true,"message":"No internet reachability detected. Aborting apk install."}\n'
		return 0
	fi

	if ! command -v apk >/dev/null 2>&1; then
		printf '{"ok":false,"offline":false,"message":"apk package manager not found."}\n'
		return 0
	fi

	local out rc
	# shellcheck disable=SC2086
	out="$(timeout 120 apk update 2>&1 && timeout 600 apk add $pkgs 2>&1)"
	rc=$?
	if [ "$rc" -eq 0 ]; then
		printf '{"ok":true,"offline":false,"message":"Installed %s via apk.","log":"%s"}\n' \
			"$pkgs" "$(printf '%s' "$out" | json_escape)"
	else
		printf '{"ok":false,"offline":false,"exit_code":%d,"message":"apk install failed for %s (exit %d).","log":"%s"}\n' \
			"$rc" "$pkgs" "$rc" "$(printf '%s' "$out" | json_escape)"
	fi
}

run_coremark() {
	if ! command -v coremark >/dev/null 2>&1; then
		printf '{"ok":false,"suite":"coremark","error":"coremark binary not installed","rows":[],"log":""}\n'
		return 0
	fi

	local t0 f0 out rc t1 f1 score cpmhz secs threads
	t0="$(read_cpu_temp)"
	f0="$(read_cpu_mhz)"
	out="$(timeout 180 coremark 2>&1)"
	rc=$?
	t1="$(read_cpu_temp)"
	f1="$(read_cpu_mhz)"

	score="$(printf '%s\n' "$out" | awk -F':' '/CoreMark 1\.0/{gsub(/^[ \t]+|[ \t]+$/,"",$2); split($2,a," "); print a[1]; exit}')"
	secs="$(printf '%s\n' "$out" | awk -F':' '/Total time \(secs\)/{gsub(/^[ \t]+|[ \t]+$/,"",$2); print $2; exit}')"
	# the thread count is fixed when coremark is built
	threads="$(printf '%s\n' "$out" | awk -F':' '/Parallel (PThreads|Fork|Sockets)/{gsub(/[ \t]/,"",$2); print $2; exit}')"
	case "$threads" in ''|*[!0-9]*|0) threads=1 ;; esac
	if [ -n "$score" ] && [ "$f1" -gt 0 ] 2>/dev/null; then
		cpmhz="$(awk -v s="$score" -v m="$f1" -v c="$threads" 'BEGIN { printf "%.2f / thread (%.2f total)", (s / c) / m, s / m }')"
	else
		cpmhz="-"
	fi

	printf '{"ok":%s,"suite":"coremark","exit_code":%d,"temp_start":%s,"temp_end":%s,"freq_mhz":%s,"rows":[' \
		"$([ "$rc" -eq 0 ] && echo true || echo false)" "$rc" "$t0" "$t1" "$f1"
	printf '{"metric":"CoreMark 1.0 Score","value":"%s iter/s","detail":"%d thread(s), %s s"},' "${score:-N/A}" "$threads" "${secs:-?}"
	printf '{"metric":"CoreMark / MHz","value":"%s","detail":"Measured at %s MHz (start %s MHz)"}' "$cpmhz" "$f1" "$f0"
	printf '],"error":"%s","log":"%s"}\n' \
		"$([ "$rc" -ne 0 ] && echo "coremark exited with code $rc" || echo "")" \
		"$(printf '%s' "$out" | json_escape)"
}

run_openssl_one() {
	local alg="$1" multi="$2" out val
	if [ "$multi" -eq 1 ]; then
		out="$(timeout 30 openssl speed -seconds 1 -bytes 16384 -multi "$cores" -evp "$alg" 2>&1)"
	else
		out="$(timeout 30 openssl speed -seconds 1 -bytes 16384 -evp "$alg" 2>&1)"
	fi
	val="$(printf '%s\n' "$out" | grep -iE "^${alg}[[:space:]]" | tail -n 1 | awk '{print $NF}' | tr -d 'k')"
	if [ -n "$val" ]; then
		awk -v v="$val" 'BEGIN { printf "%.1f MB/s", v / 1000.0 }'
	else
		printf 'ERR'
	fi
}

run_crypto() {
	if ! command -v openssl >/dev/null 2>&1; then
		printf '{"ok":false,"suite":"crypto","error":"openssl-util not installed","rows":[],"log":""}\n'
		return 0
	fi

	local t0 f0 t1 f1 a1 am b1 bm s1 sm c1 cm
	t0="$(read_cpu_temp)"
	f0="$(read_cpu_mhz)"
	a1="$(run_openssl_one aes-128-gcm 0)"
	am="$(run_openssl_one aes-128-gcm 1)"
	b1="$(run_openssl_one aes-256-cbc 0)"
	bm="$(run_openssl_one aes-256-cbc 1)"
	s1="$(run_openssl_one sha256 0)"
	sm="$(run_openssl_one sha256 1)"
	c1="$(run_openssl_one chacha20-poly1305 0)"
	cm="$(run_openssl_one chacha20-poly1305 1)"
	t1="$(read_cpu_temp)"
	f1="$(read_cpu_mhz)"

	printf '{"ok":true,"suite":"crypto","exit_code":0,"temp_start":%s,"temp_end":%s,"freq_mhz":%s,"rows":[' "$t0" "$t1" "$f1"
	printf '{"metric":"AES-128-GCM (ARMv8 CE)","value":"1T: %s | %dT: %s","detail":"16 KB block, EVP"},' "$a1" "$cores" "$am"
	printf '{"metric":"AES-256-CBC (ARMv8 CE)","value":"1T: %s | %dT: %s","detail":"16 KB block, EVP"},' "$b1" "$cores" "$bm"
	printf '{"metric":"SHA-256 (ARMv8 CE)","value":"1T: %s | %dT: %s","detail":"16 KB block, EVP"},' "$s1" "$cores" "$sm"
	printf '{"metric":"ChaCha20-Poly1305 (NEON / WireGuard)","value":"1T: %s | %dT: %s","detail":"16 KB block, EVP"}' "$c1" "$cores" "$cm"
	printf '],"error":"","log":"openssl speed -seconds 1 -evp (1T & %dT) @ %s->%s MHz"}\n' "$cores" "$f0" "$f1"
}

run_stress() {
	if ! command -v stress-ng >/dev/null 2>&1; then
		printf '{"ok":false,"suite":"stress","error":"stress-ng not installed (click Install Missing Packages)","rows":[],"log":""}\n'
		return 0
	fi

	local t0 f0 out rc t1 f1 cpu_ops cache_ops vm_ops
	t0="$(read_cpu_temp)"
	f0="$(read_cpu_mhz)"
	out="$(timeout 60 stress-ng --cpu "$cores" --cpu-method matrixprod --cache "$cores" --vm 1 --vm-bytes 32M --metrics-brief -t 5s 2>&1)"
	rc=$?
	t1="$(read_cpu_temp)"
	f1="$(read_cpu_mhz)"

	cpu_ops="$(printf '%s\n' "$out" | awk '/stressor.*cpu[[:space:]]/ || /] cpu[[:space:]]+/{print $(NF-1); exit}')"
	cache_ops="$(printf '%s\n' "$out" | awk '/] cache[[:space:]]+/{print $(NF-1); exit}')"
	vm_ops="$(printf '%s\n' "$out" | awk '/] vm[[:space:]]+/{print $(NF-1); exit}')"

	printf '{"ok":%s,"suite":"stress","exit_code":%d,"temp_start":%s,"temp_end":%s,"freq_mhz":%s,"rows":[' \
		"$([ "$rc" -eq 0 ] && echo true || echo false)" "$rc" "$t0" "$t1" "$f1"
	printf '{"metric":"CPU MatrixProd (%dT, 5s)","value":"%s bogo ops/s","detail":"Real-time throughput"},' "$cores" "${cpu_ops:-N/A}"
	printf '{"metric":"Cache Thrash (%dT, 5s)","value":"%s bogo ops/s","detail":"L1/L2 coherency & bandwidth"},' "$cores" "${cache_ops:-N/A}"
	printf '{"metric":"Memory VM (32 MB, 5s)","value":"%s bogo ops/s","detail":"DDR3 read/write @ %s->%s MHz"}' "${vm_ops:-N/A}" "$f0" "$f1"
	printf '],"error":"%s","log":"%s"}\n' \
		"$([ "$rc" -ne 0 ] && echo "stress-ng exited with code $rc" || echo "")" \
		"$(printf '%s' "$out" | json_escape)"
}

# Runs a job in the background so that rpcd is not blocked. The child keeps
# the lock until it ends, and the result file appears when it is done.
cmd_start() {
	exec 8>"$LOCK"
	flock -n 8 || return 2
	rm -f "$RESULT" "$RESULT.tmp"
	(
		"$0" "$@" > "$RESULT.tmp" 2>&1
		mv "$RESULT.tmp" "$RESULT"
	) </dev/null >/dev/null 2>&1 &
}

cmd_result() {
	if [ -f "$RESULT" ]; then
		cat "$RESULT"
	else
		printf '{"pending":true}\n'
	fi
}

case "$1" in
	status)  cmd_status ;;
	start)   shift; cmd_start "$@" ;;
	result)  cmd_result ;;
	install) cmd_install "$2" ;;
	coremark) run_coremark ;;
	crypto)  run_crypto ;;
	stress)  run_stress ;;
	*)
		printf '{"ok":false,"error":"Usage: cpufreq-bench.sh {status|start|result|install|coremark|crypto|stress}"}\n'
		exit 1
		;;
esac
