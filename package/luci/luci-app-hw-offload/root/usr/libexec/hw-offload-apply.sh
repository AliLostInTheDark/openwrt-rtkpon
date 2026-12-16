#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Direct kernel/module-level offload applier for Cortina PPE, WFO, and rtw89

. /lib/functions.sh

write_sysfs() {
	local path="$1" val="$2"
	[ -n "$val" ] && [ -w "$path" ] && printf '%s' "$val" > "$path" 2>/dev/null || true
}

is_uint() {
	case "$1" in
	''|*[!0-9]*) return 1 ;;
	esac
}

# a decimal number such as 0.1 for the "tc red probability" argument
is_prob() {
	case "$1" in
	''|*[!0-9.]*|*.*.*|.|.*|*.) return 1 ;;
	esac
}

apply_all() {
	local eth_ppe_hw pkt_steer
	local fw_tx_mode dis_lmt dis_ps dl_ofdma ul_ofdma
	local cur_fo cur_hw cur_ps phy

	config_load hw_offload
	config_get_bool eth_ppe_hw main eth_ppe_hw 1
	config_get_bool pkt_steer main packet_steering 1


	config_get_bool fw_tx_mode main rtw89_fw_tx_mode 1
	config_get_bool dis_lmt main rtw89_disable_txpwr_lmt 1
	config_get_bool dis_ps main rtw89_disable_ps_mode 1
	config_get dl_ofdma main rtw89_dl_ofdma ""
	config_get ul_ofdma main rtw89_ul_ofdma ""

	# 1. Ethernet / Cortina PPE hardware flow offload via firewall4
	cur_fo="$(uci -q get firewall.@defaults[0].flow_offloading)"
	cur_hw="$(uci -q get firewall.@defaults[0].flow_offloading_hw)"
	if [ "$eth_ppe_hw" -eq 1 ]; then
		if [ "$cur_fo" != "1" ] || [ "$cur_hw" != "1" ]; then
			uci set firewall.@defaults[0].flow_offloading='1'
			uci set firewall.@defaults[0].flow_offloading_hw='1'
			uci commit firewall
			[ -x /etc/init.d/firewall ] && /etc/init.d/firewall reload >/dev/null 2>&1 || true
		fi
	else
		if [ "$cur_hw" = "1" ] || [ "$cur_fo" = "1" ]; then
			uci set firewall.@defaults[0].flow_offloading='0'
			uci set firewall.@defaults[0].flow_offloading_hw='0'
			uci commit firewall
			[ -x /etc/init.d/firewall ] && /etc/init.d/firewall reload >/dev/null 2>&1 || true
		fi
	fi

	# 2. Packet steering (RPS/XPS)
	cur_ps="$(uci -q get network.globals.packet_steering)"
	if [ "$cur_ps" != "$pkt_steer" ]; then
		uci set network.globals.packet_steering="$pkt_steer"
		uci commit network
	fi

	# 3. rtw89 runtime module parameters & per-radio debugfs
	if [ -d /sys/module/rtw89_core/parameters ]; then
		write_sysfs /sys/module/rtw89_core/parameters/disable_txpwr_lmt "$dis_lmt"
		write_sysfs /sys/module/rtw89_core/parameters/disable_ps_mode "$dis_ps"
	fi

	for phy in /sys/kernel/debug/ieee80211/*/rtw89; do
		[ -d "$phy" ] || continue
		case "$dl_ofdma" in 0|1) write_sysfs "$phy/dl_ofdma" "$dl_ofdma" ;; esac
		case "$ul_ofdma" in 0|1) write_sysfs "$phy/ul_ofdma" "$ul_ofdma" ;; esac
	done

	# Persist boot-time rtw89 options (preserving rtw89_pci line); write only
	# on a change so that the boot-time run does not wear the flash
	if [ -d /etc/modules.d ]; then
		local pci_line="rtw89_pci disable_clkreq=1 disable_aspm_l1=1 disable_aspm_l1ss=1"
		local opts_file=/etc/modules.d/60-rtw89-options opts
		if [ -f "$opts_file" ]; then
			local existing_pci
			existing_pci="$(grep '^rtw89_pci ' "$opts_file" | head -n 1)"
			[ -n "$existing_pci" ] && pci_line="$existing_pci"
		fi
		opts="$(printf 'rtw89_core disable_ps_mode=%d fw_tx_mode=%d disable_txpwr_lmt=%d\n%s\n' \
			"$dis_ps" "$fw_tx_mode" "$dis_lmt" "$pci_line")"
		[ "$opts" = "$(cat "$opts_file" 2>/dev/null)" ] ||
			printf '%s\n' "$opts" > "$opts_file"
	fi

	# 4. Hardware TE WRED (GPON pon0) & L2 TE Ingress Port Policer (lan1..lan4)
	if command -v tc >/dev/null 2>&1; then
		local wan_wred wred_min wred_max wred_prob wred_lim
		local pol_port pol_rate pol_burst p

		config_get_bool wan_wred main wan_wred_enable 0
		config_get wred_min main wan_wred_min "8192"
		config_get wred_max main wan_wred_max "32768"
		config_get wred_prob main wan_wred_prob "0.1"
		config_get pol_port main lan_policer_port ""
		config_get pol_rate main lan_policer_rate ""
		config_get pol_burst main lan_policer_burst "32"

		if [ -d /sys/class/net/pon0 ]; then
			if [ "$wan_wred" -eq 1 ] && is_uint "$wred_min" && is_uint "$wred_max" &&
			   is_prob "$wred_prob"; then
				wred_lim=$((wred_max * 2))
				[ "$wred_lim" -lt 65536 ] && wred_lim=65536
				tc qdisc replace dev pon0 root red limit "$wred_lim" \
					min "$wred_min" max "$wred_max" avpkt 1000 \
					probability "$wred_prob" >/dev/null 2>&1 || true
			else
				tc qdisc show dev pon0 | grep -q 'qdisc red ' && \
					tc qdisc del dev pon0 root >/dev/null 2>&1 || true
			fi
		fi

		for p in lan1 lan2 lan3 lan4; do
			[ -d "/sys/class/net/$p" ] || continue
			tc filter del dev "$p" ingress >/dev/null 2>&1 || true
			if [ "$p" = "$pol_port" ] && is_uint "$pol_rate" && [ "$pol_rate" -gt 0 ] &&
			   is_uint "$pol_burst"; then
				tc qdisc replace dev "$p" clsact >/dev/null 2>&1 || true
				tc filter add dev "$p" ingress matchall \
					action police rate "${pol_rate}mbit" burst "${pol_burst}k" drop \
					>/dev/null 2>&1 || true
			fi
		done
	fi
}

case "$1" in
	apply)
		apply_all
		;;
	apply_reboot)
		apply_all
		sync
		(sleep 1 && reboot) >/dev/null 2>&1 &
		;;
	*)
		echo "Usage: $0 {apply|apply_reboot}" >&2
		exit 1
		;;
esac
