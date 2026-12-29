/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_PORT_STATS_H
#define OMCID_PORT_STATS_H
#include <linux/types.h>

int omcid_port_stats(const char *ifname, const char *const *names, unsigned int count,
		     __u64 *value);
#endif
