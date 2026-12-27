# Settings of the Realtek RTOS firmware

# Print a settings block: realtek_rtos_settings <partition> [offset]
#
# A block holds an XML text with entries of the form <V N="..." V="..."/>. It
# starts with the big-endian 32-bit compressed length and a 32-bit additive sum
# (mod 2^32) of big-endian 16-bit payload words (an odd trailing byte sits in
# the high byte). The payload is LZSS with a 4096-byte space-filled window
# starting at index 4096 - 18 and match lengths of 3 to 18 bytes.
realtek_rtos_settings()
{
	local part
	local offset=$((${2:-0}))
	local len

	part=$(find_mtd_part "$1")
	[ -n "$part" ] || return

	len=$(hexdump -v -s $offset -n 4 -e '1/1 "%02x"' "$part")
	[ ${#len} -eq 8 ] || return
	len=$((0x$len + 8))
	[ $len -gt 8 ] && [ $len -le 65536 ] || return

	hexdump -v -s $offset -n $len -e '1/1 "%u\n"' "$part" | awk '
		function put(c) {
			win[r] = c
			r = (r + 1) % 4096
			printf "%c", c
		}
		{ d[NR - 1] = $1 }
		END {
			n = 8 + ((d[0] * 256 + d[1]) * 256 + d[2]) * 256 + d[3]
			if (n > NR)
				exit
			csum = ((d[4] * 256 + d[5]) * 256 + d[6]) * 256 + d[7]
			sum = 0
			for (i = 8; i + 1 < n; i += 2)
				sum = (sum + d[i] * 256 + d[i + 1]) % 4294967296
			if (i < n)
				sum = (sum + d[i] * 256) % 4294967296
			if (sum != csum)
				exit
			for (i = 0; i < 4096; i++)
				win[i] = 32
			r = 4096 - 18
			for (i = 8; i < n; ) {
				flags = d[i++]
				for (b = 0; b < 8 && i < n; b++) {
					if (flags % 2) {
						put(d[i++])
					} else {
						if (i + 1 >= n)
							exit
						pos = d[i] + int(d[i + 1] / 16) * 256
						len = d[i + 1] % 16 + 3
						i += 2
						for (k = 0; k < len; k++)
							put(win[(pos + k) % 4096])
					}
					flags = int(flags / 2)
				}
			}
		}'
}

# Print the value of an entry: realtek_rtos_value <name> < settings
realtek_rtos_value()
{
	sed -n 's/.*<V N="'"$1"'" V="\([^"]*\)".*/\1/p' | head -n1
}
