// SPDX-License-Identifier: GPL-2.0-only
/*
 * Count the frames that reach the CPU on the LAN and PON ports, by VLAN and kind.
 *
 * If the router and the OLT use different VLANs, there is no traffic and no error
 * either. The switch forwards the frames of the subscriber by itself, so they do not
 * show in a capture on the CPU. But the CPU gets a copy of each broadcast, and a
 * router starts every connection with one (ARP, DHCP or PPPoE). Its tag is the VLAN
 * that the router uses.
 *
 * Only the counts are kept, not the addresses or contents of the frames. The file is
 * on the tmpfs, so a restart of the device starts a new record.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>

#define OUTPUT		"/var/run/xpon-frames.json"
#define WRITE_SEC	5
/* A device that sends frames with many types or VLANs must not use up the memory */
#define MAX_ENTRIES	96
#define UNTAGGED	(-1)

#define PORT_DHCP_SERVER	67
#define PORT_DHCP_CLIENT	68

static const char *const ports[] = { "lan1", "lan2", "pon0" };
#define NUM_PORTS	(sizeof(ports) / sizeof(ports[0]))

struct entry {
	unsigned int port;
	int vid;
	bool broadcast;
	char kind[20];
	unsigned long count;
	long first, last;
};

static struct entry entries[MAX_ENTRIES];
static unsigned int num_entries;
static unsigned long not_listed;
static unsigned int ifindex[NUM_PORTS];

static long uptime(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_BOOTTIME, &ts);

	return ts.tv_sec;
}

static unsigned int get16(const unsigned char *p)
{
	return p[0] << 8 | p[1];
}

static const char *pppoe_kind(unsigned int code)
{
	switch (code) {
	case 0x09: return "PPPoE PADI";
	case 0x07: return "PPPoE PADO";
	case 0x19: return "PPPoE PADR";
	case 0x65: return "PPPoE PADS";
	case 0xa7: return "PPPoE PADT";
	default: return "PPPoE other";
	}
}

static const char *ipv4_kind(const unsigned char *ip, size_t len)
{
	size_t header = len ? (ip[0] & 0xf) * 4 : 0;

	if (len < 20 || ip[9] != IPPROTO_UDP || len < header + 4)
		return "IPv4";
	switch (get16(ip + header + 2)) {
	case PORT_DHCP_SERVER: return "DHCP request";
	case PORT_DHCP_CLIENT: return "DHCP reply";
	default: return "IPv4";
	}
}

static void get_kind(char *kind, size_t size, const unsigned char *frame, size_t len)
{
	const unsigned char *payload = frame + ETH_HLEN;
	unsigned int type = get16(frame + 12);
	const char *name = NULL;

	len -= ETH_HLEN;
	if (type < ETH_P_802_3_MIN)
		name = "802.2";
	else if (type == ETH_P_PPP_DISC && len >= 2)
		name = pppoe_kind(payload[1]);
	else if (type == ETH_P_PPP_SES)
		name = "PPPoE session";
	else if (type == ETH_P_ARP && len >= 8)
		name = get16(payload + 6) == 1 ? "ARP request" : "ARP reply";
	else if (type == ETH_P_IP)
		name = ipv4_kind(payload, len);
	else if (type == ETH_P_IPV6)
		name = "IPv6";
	else if (type == ETH_P_8021Q || type == ETH_P_8021AD)
		name = "second VLAN tag";

	if (name)
		snprintf(kind, size, "%s", name);
	else
		snprintf(kind, size, "type 0x%04x", type);
}

/* A frame that has no entry and finds the table full only adds to not_listed. */
static void count_frame(unsigned int port, int vid, const unsigned char *frame, size_t len)
{
	struct entry new = { .port = port, .vid = vid, .broadcast = frame[0] & 1 };
	struct entry *e;

	get_kind(new.kind, sizeof(new.kind), frame, len);
	for (e = entries; e < entries + num_entries; e++)
		if (e->port == port && e->vid == vid && e->broadcast == new.broadcast &&
		    !strcmp(e->kind, new.kind))
			break;

	if (e == entries + num_entries) {
		if (num_entries == MAX_ENTRIES) {
			not_listed++;
			return;
		}
		num_entries++;
		new.first = uptime();
		*e = new;
	}
	e->count++;
	e->last = uptime();
}

/* Replace the file in one step, so that a reader never sees half of it. */
static void write_counts(void)
{
	FILE *f = fopen(OUTPUT ".new", "w");
	unsigned int i;

	if (!f)
		return;

	fprintf(f, "{\"now\":%ld,\"not_listed\":%lu,\"frames\":[", uptime(), not_listed);
	for (i = 0; i < num_entries; i++) {
		const struct entry *e = &entries[i];

		fprintf(f, "%s\n{\"port\":\"%s\",\"vid\":%d,\"kind\":\"%s\",\"broadcast\":%s,"
			"\"count\":%lu,\"first\":%ld,\"last\":%ld}", i ? "," : "",
			ports[e->port], e->vid, e->kind, e->broadcast ? "true" : "false",
			e->count, e->first, e->last);
	}
	fprintf(f, "\n]}\n");
	if (!fclose(f))
		rename(OUTPUT ".new", OUTPUT);
}

static int open_socket(void)
{
	int fd = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
	struct timeval timeout = { .tv_sec = WRITE_SEC };
	int on = 1;

	/*
	 * The kernel removes the tag from the frame and passes it as auxiliary data.
	 * The frames that the ONU sends itself do not tell anything about the router.
	 * The timeout is there to write the file when no frames arrive.
	 */
	if (fd < 0 ||
	    setsockopt(fd, SOL_PACKET, PACKET_AUXDATA, &on, sizeof(on)) ||
	    setsockopt(fd, SOL_PACKET, PACKET_IGNORE_OUTGOING, &on, sizeof(on)) ||
	    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)))
		return -1;

	return fd;
}

static int get_vid(struct msghdr *msg)
{
	struct cmsghdr *cmsg;

	for (cmsg = CMSG_FIRSTHDR(msg); cmsg; cmsg = CMSG_NXTHDR(msg, cmsg)) {
		struct tpacket_auxdata aux;

		if (cmsg->cmsg_level != SOL_PACKET || cmsg->cmsg_type != PACKET_AUXDATA)
			continue;
		memcpy(&aux, CMSG_DATA(cmsg), sizeof(aux));
		if (aux.tp_status & TP_STATUS_VLAN_VALID)
			return aux.tp_vlan_tci & 0xfff;
	}

	return UNTAGGED;
}

static void receive(int fd)
{
	union {
		struct cmsghdr align;
		char buf[CMSG_SPACE(sizeof(struct tpacket_auxdata))];
	} control;
	unsigned char frame[128];
	struct sockaddr_ll from;
	struct iovec iov = { .iov_base = frame, .iov_len = sizeof(frame) };
	struct msghdr msg = {
		.msg_name = &from, .msg_namelen = sizeof(from),
		.msg_iov = &iov, .msg_iovlen = 1,
		.msg_control = &control, .msg_controllen = sizeof(control),
	};
	ssize_t len = recvmsg(fd, &msg, 0);
	unsigned int i;

	if (len < ETH_HLEN)
		return;
	for (i = 0; i < NUM_PORTS; i++)
		if (ifindex[i] && ifindex[i] == (unsigned int)from.sll_ifindex)
			count_frame(i, get_vid(&msg), frame, len);
}

int main(void)
{
	int fd = open_socket();
	long next = 0;
	unsigned int i;

	if (fd < 0) {
		fprintf(stderr, "xpon-frames: %s\n", strerror(errno));
		return 1;
	}

	for (;;) {
		if (uptime() >= next) {
			/* A port can go and come back with another index */
			for (i = 0; i < NUM_PORTS; i++)
				ifindex[i] = if_nametoindex(ports[i]);
			write_counts();
			next = uptime() + WRITE_SEC;
		}
		receive(fd);
	}
}
