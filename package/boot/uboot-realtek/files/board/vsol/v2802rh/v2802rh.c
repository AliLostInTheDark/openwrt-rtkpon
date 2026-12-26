// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Board support for the VSOL V2802RH
 */

#include <config.h>
#include <env.h>
#include <errno.h>
#include <hexdump.h>
#include <init.h>
#include <malloc.h>
#include <net.h>
#include <linux/sizes.h>
#include <linux/string.h>
#include <asm/unaligned.h>

/*
 * The vendor firmware stores its settings as an XML text compressed with LZSS.
 * A match refers to a window of 4 KiB, which starts out filled with spaces.
 */
#define SETTINGS_ADDR		(CFG_SYS_FLASH_BASE + 0x2c000)
#define SETTINGS_SIZE		SZ_4K
#define SETTINGS_HEADER		8	/* length and checksum of the data */
#define SETTINGS_MAC		"<V N=\"ELAN_MAC_ADDR\" V=\""

#define LZSS_WINDOW		SZ_4K
#define LZSS_MIN_MATCH		3
#define LZSS_MAX_MATCH		18

static u32 settings_checksum(const u8 *data, u32 len)
{
	u32 i, sum = 0;

	for (i = 0; i < len; i++)
		sum += i & 1 ? data[i] : data[i] << 8;

	return sum;
}

/* Returns the length of the text, which is after the window in @out */
static u32 lzss_decompress(const u8 *in, u32 in_len, char *out, u32 out_len)
{
	u32 i = 0, o = LZSS_WINDOW, pos, len;
	u32 flags = 0;

	memset(out, ' ', LZSS_WINDOW);

	while (i < in_len) {
		/* Eight flags, bit 8 marks the end of them */
		if (flags <= 1)
			flags = in[i++] | BIT(8);

		if (flags & 1) {
			if (i >= in_len || o >= out_len)
				break;
			out[o++] = in[i++];
		} else {
			if (i + 1 >= in_len)
				break;
			pos = in[i] | (in[i + 1] & 0xf0) << 4;
			len = (in[i + 1] & 0xf) + LZSS_MIN_MATCH;
			i += 2;
			if (len > out_len - o)
				break;

			/* The text starts at the end of the window */
			pos = (o - LZSS_MAX_MATCH - pos) % LZSS_WINDOW;
			if (!pos)
				pos = LZSS_WINDOW;
			for (; len; len--, o++)
				out[o] = out[o - pos];
		}
		flags >>= 1;
	}

	return o - LZSS_WINDOW;
}

static int settings_get_mac(u8 *mac)
{
	char *out, *text, *val;
	int ret = -EINVAL;
	u8 *data;
	u32 len;

	data = malloc(SETTINGS_SIZE);
	out = malloc(SZ_64K);
	if (!data || !out) {
		ret = -ENOMEM;
		goto out;
	}

	memcpy(data, (void *)SETTINGS_ADDR, SETTINGS_SIZE);

	len = get_unaligned_be32(data);
	if (len > SETTINGS_SIZE - SETTINGS_HEADER ||
	    settings_checksum(data + SETTINGS_HEADER, len) !=
	    get_unaligned_be32(data + 4))
		goto out;

	text = out + LZSS_WINDOW;
	len = lzss_decompress(data + SETTINGS_HEADER, len, out, SZ_64K - 1);
	text[len] = '\0';

	val = strstr(text, SETTINGS_MAC);
	if (val && !hex2bin(mac, val + strlen(SETTINGS_MAC), ARP_HLEN) &&
	    is_valid_ethaddr(mac))
		ret = 0;

out:
	free(out);
	free(data);

	return ret;
}

/* Linux reads the MAC address from the environment, so it has to be saved */
int board_late_init(void)
{
	u8 mac[ARP_HLEN];

	if (eth_env_get_enetaddr("ethaddr", mac))
		return 0;

	if (settings_get_mac(mac)) {
		net_random_ethaddr(mac);
		printf("No MAC address in the factory settings, using %pM\n",
		       mac);
	}

	eth_env_set_enetaddr("ethaddr", mac);
	env_save();

	return 0;
}
