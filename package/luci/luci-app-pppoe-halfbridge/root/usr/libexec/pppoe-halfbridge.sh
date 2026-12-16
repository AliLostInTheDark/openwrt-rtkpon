#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# PPPoE Half-Bridge helper for OpenWrt (netifd + nbdhcpd + nbdhcp6d + nftables)

. /lib/functions.sh
. /lib/functions/network.sh

STATE_FILE="/tmp/pppoe-halfbridge.state"
LEASE4_FILE="/tmp/pppoe-halfbridge.leases"
PIN4_FILE="/tmp/pppoe-halfbridge.pins"
PID4_FILE="/var/run/nbdhcpd.pid"
LEASE6_FILE="/tmp/pppoe-halfbridge6.leases"
PIN6_FILE="/tmp/pppoe-halfbridge6.pins"
PID6_FILE="/var/run/nbdhcp6d.pid"
NFT_TABLE="pppoe_halfbridge"

valid_ipv4() {
	local ip="$1" IFS=. octet n=0

	case "$ip" in
	''|*[!0-9.]*|.*|*.|*..*) return 1 ;;
	esac
	for octet in $ip; do
		[ "$octet" -le 255 ] || return 1
		n=$((n + 1))
	done
	[ "$n" -eq 4 ]
}

valid_cidr() {
	local len="${1#*/}"

	[ "$len" != "$1" ] && valid_ipv4 "${1%/*}" || return 1
	case "$len" in
	''|*[!0-9]*) return 1 ;;
	esac
	[ "$len" -le 32 ]
}

valid_ifname() {
	case "$1" in
	''|*[!A-Za-z0-9_.@-]*) return 1 ;;
	esac
}

valid_lease_time() {
	case "$1" in
	''|*[!0-9smhd]*) return 1 ;;
	esac
}

lease_to_secs() {
	local v="$1" n
	case "$v" in
	*s) n="${v%s}"; echo "$n" ;;
	*m) n="${v%m}"; echo $((n * 60)) ;;
	*h) n="${v%h}"; echo $((n * 3600)) ;;
	*d) n="${v%d}"; echo $((n * 86400)) ;;
	*)  echo "${v:-300}" ;;
	esac
}

load_cfg() {
	config_load pppoe_halfbridge
	config_get_bool ENABLED main enabled 0
	config_get WAN_IFACE main wan_iface "wan"
	config_get LAN_IFACE main lan_iface "lan1"
	config_get GATEWAY main gateway "192.0.2.1"
	config_get LEASE_TIME main lease_time "5m"
	config_get ROUTED_SUBNET main routed_subnet ""

	valid_ifname "$WAN_IFACE" && valid_ifname "$LAN_IFACE" &&
	valid_ipv4 "$GATEWAY" && valid_lease_time "$LEASE_TIME" &&
	{ [ -z "$ROUTED_SUBNET" ] || valid_cidr "$ROUTED_SUBNET"; } && return 0

	logger -t pppoe-halfbridge "invalid configuration, half-bridge not applied"
	ENABLED=0
}

resolve_lan_dev() {
	local dev
	network_get_device dev "$LAN_IFACE" 2>/dev/null
	[ -n "$dev" ] || dev="$LAN_IFACE"
	echo "$dev"
}

stop_pid() {
	local pf="$1" pid
	if [ -f "$pf" ]; then
		pid="$(cat "$pf" 2>/dev/null)"
		[ -n "$pid" ] && kill "$pid" 2>/dev/null || true
		rm -f "$pf"
	fi
}

teardown() {
	local old_ip old_dev old_gw old_sub

	stop_pid "$PID4_FILE"
	stop_pid "$PID6_FILE"

	if [ -f "$STATE_FILE" ]; then
		{ read -r old_ip; read -r old_dev; read -r old_gw; read -r old_sub; } < "$STATE_FILE"
		[ -n "$old_ip" ] && [ -n "$old_dev" ] && \
			ip route del "${old_ip}/32" dev "$old_dev" 2>/dev/null || true
		[ -n "$old_sub" ] && [ -n "$old_dev" ] && \
			ip route del "$old_sub" dev "$old_dev" 2>/dev/null || true
		[ -n "$old_gw" ] && [ -n "$old_dev" ] && \
			ip addr del "${old_gw}/32" dev "$old_dev" 2>/dev/null || true
		[ -n "$old_dev" ] && \
			ip -6 addr del fe80::1/64 dev "$old_dev" 2>/dev/null || true
		rm -f "$STATE_FILE"
	fi

	nft delete table inet "$NFT_TABLE" 2>/dev/null || true
}

get_wan6_prefix() {
	local iface pfx
	for iface in "${WAN_IFACE}6" "$WAN_IFACE"; do
		pfx="$(ubus call "network.interface.$iface" status 2>/dev/null | \
			jsonfilter -e '@["ipv6-prefix"][0].address' -e '@["ipv6-prefix"][0].mask' 2>/dev/null | \
			awk 'NR==1{a=$0} NR==2{m=$0} END{if(a!="" && m!="") printf "%s/%s", a, m}')"
		if [ -n "$pfx" ]; then
			echo "$pfx"
			return 0
		fi
	done
}

apply() {
	load_cfg
	teardown

	[ "$ENABLED" -eq 1 ] || return 0

	local wan_ip wan_dev lan_dev wan_mtu lease_sec wan6_pfx
	network_flush_cache
	network_get_ipaddr wan_ip "$WAN_IFACE" 2>/dev/null || return 0
	network_get_device wan_dev "$WAN_IFACE" 2>/dev/null || return 0
	[ -n "$wan_ip" ] && [ -n "$wan_dev" ] || return 0

	lan_dev="$(resolve_lan_dev)"
	[ -d "/sys/class/net/$lan_dev" ] || return 0

	wan_mtu="$(cat "/sys/class/net/$wan_dev/mtu" 2>/dev/null || echo 1492)"
	lease_sec="$(lease_to_secs "$LEASE_TIME")"
	[ "$lease_sec" -ge 60 ] 2>/dev/null || lease_sec=300

	# Point-to-point gateway IP on LAN interface
	ip addr replace "${GATEWAY}/32" dev "$lan_dev" 2>/dev/null || true

	# Route the WAN /32 (and optional routed subnet) to the downstream router
	ip route replace "${wan_ip}/32" dev "$lan_dev" metric 10 2>/dev/null || true
	if [ -n "$ROUTED_SUBNET" ]; then
		ip route replace "$ROUTED_SUBNET" dev "$lan_dev" metric 10 2>/dev/null || true
	fi

	# Skip masquerade for the passed-through WAN IP while keeping flowtable HW offload
	nft -f - <<EOF
table inet $NFT_TABLE {
	chain postrouting {
		type nat hook postrouting priority srcnat - 5; policy accept;
		oifname "$wan_dev" ip saddr $wan_ip accept
	}
}
EOF

	# Start standalone IPv4 half-bridge DHCP server (nbdhcpd)
	if [ -x /usr/sbin/nbdhcpd ]; then
		/usr/sbin/nbdhcpd \
			-i "$lan_dev" \
			-s "$GATEWAY" \
			-a "$wan_ip" \
			-t "$lease_sec" \
			-d "$GATEWAY" \
			-m "$wan_mtu" \
			-l "$LEASE4_FILE" \
			-p "$PIN4_FILE" \
			-P </dev/null >/dev/null 2>&1 9>&- &
		echo $! > "$PID4_FILE"
	fi

	# Start standalone IPv6 PD/RA half-bridge server (nbdhcp6d) if ISP delegated a prefix
	wan6_pfx="$(get_wan6_prefix)"
	if [ -n "$wan6_pfx" ] && [ -x /usr/sbin/nbdhcp6d ]; then
		ip -6 addr replace fe80::1/64 dev "$lan_dev" nodad 2>/dev/null || true
		/usr/sbin/nbdhcp6d \
			-i "$lan_dev" \
			-s fe80::1 \
			-p "$wan6_pfx" \
			-t "$lease_sec" \
			-m "$wan_mtu" \
			-l "$LEASE6_FILE" \
			-k "$PIN6_FILE" \
			-P </dev/null >/dev/null 2>&1 9>&- &
		echo $! > "$PID6_FILE"
	fi

	printf '%s\n' "$wan_ip" "$lan_dev" "$GATEWAY" "$ROUTED_SUBNET" "$wan6_pfx" > "$STATE_FILE"
}

clear_leases() {
	rm -f "$LEASE4_FILE" "$PIN4_FILE" "$LEASE6_FILE" "$PIN6_FILE"
	apply
}

# hotplug, the init script and rpcd can call this at the same time
exec 9>/var/lock/pppoe-halfbridge.lock
flock -x 9

case "$1" in
	apply) apply ;;
	teardown) teardown ;;
	clear_leases) clear_leases ;;
	*) echo "Usage: $0 {apply|teardown|clear_leases}" >&2; exit 1 ;;
esac
