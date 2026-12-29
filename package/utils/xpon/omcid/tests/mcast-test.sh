#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run mcast-test ($1) with a bridge, or without one if there are no user namespaces.
unshare -rnm true 2>/dev/null || exec "$1"
exec unshare -rnm sh -ec '
	mount -t sysfs sysfs /sys
	sysctl -qw net.ipv6.conf.default.disable_ipv6=1
	ip link add br-lan type bridge mcast_snooping 0
	ip link add pon0 type dummy
	ip link add lan1 type veth peer name lan1-peer
	ip addr add 192.0.2.2/24 dev lan1-peer
	for i in pon0 lan1; do ip link set $i master br-lan; done
	for i in br-lan pon0 lan1 lan1-peer; do ip link set $i up; done
	sleep 1
	exec "$0" bridge' "$1"
