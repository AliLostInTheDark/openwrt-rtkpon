#!/bin/sh
#
# Every interrupt of the SoC lands on CPU0 by default, and the generic
# steering puts both NI NAPI threads (LAN and WAN receive) on one CPU. Run
# the generic steering, then give the Ethernet receive interrupt, each NI
# NAPI thread and each Wi-Fi card a CPU of its own, and steer the receive
# stack work of each device to the other three CPUs.

/usr/libexec/network/packet-steering.uc "$@"

[ "$(uci -q get network.@globals[0].packet_steering)" = 0 ] && exit 0

. /lib/functions.sh

irq_cpu() {
	local irq

	irq=$(awk -v n="$2" '$NF == n { sub(":", "", $1); print $1 }' /proc/interrupts)
	[ -n "$irq" ] && echo "$1" > "/proc/irq/$irq/smp_affinity"
}

rps_cpus() {
	local q

	for q in /sys/class/net/$1/queues/rx-*/rps_cpus; do
		[ -e "$q" ] && echo "$2" > "$q"
	done
}

case "$(board_name)" in
vsol,hg325ax30)
	irq_cpu 2 f4325000.pcie		# RTL8852CE, 5 GHz; rtw89 NAPI runs here
	irq_cpu 4 4f4300000.ethernet-rx0
	irq_cpu 8 f4326000.pcie		# RTL8192XB, 2.4 GHz
	irq_cpu 8 xhci-hcd:usb1		# USB 3.0; keep CPU0 dedicated to WFO

	cpu=2
	for pid in $(pgrep '^napi/eth0-'); do
		taskset -p "$(printf %x $((1 << cpu)))" "$pid" >/dev/null
		cpu=$((cpu + 1))
	done

	# All CPUs but the one polling the device's NAPI
	rps_cpus eth0 b
	rps_cpus pon0 7
	for dev in /sys/class/net/*/phy80211; do
		dev=${dev%/phy80211}
		case "$(readlink "$dev/device")" in
		*0000:01:00.0) rps_cpus "${dev##*/}" d ;;
		*0001:01:00.0) rps_cpus "${dev##*/}" 7 ;;
		esac
	done
	;;
esac
