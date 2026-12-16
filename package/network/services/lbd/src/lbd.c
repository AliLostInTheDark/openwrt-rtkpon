// SPDX-License-Identifier: GPL-2.0-only
/*
 * lbd - Lightweight L2 Loopback Detection daemon for OpenWrt
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define LBD_MAX_PORTS		16
#define LBD_MAGIC		"LBDPROBE"
#define LBD_MAGIC_LEN		8
#define LBD_NONCE_LEN		8
#define LBD_DEFAULT_ETHERTYPE	0x9000
#define LBD_DEFAULT_INTERVAL	5
#define LBD_DEFAULT_RECOVERY	60
#define LBD_DEFAULT_STATE_FILE	"/tmp/lbd.json"

struct lbd_payload {
	char magic[LBD_MAGIC_LEN];
	uint8_t nonce[LBD_NONCE_LEN];
	uint16_t port_idx;
} __attribute__((packed));

struct lbd_port {
	char name[IFNAMSIZ];
	int ifindex;
	uint8_t mac[ETH_ALEN];
	bool looped;
	char origin[IFNAMSIZ];
	time_t recover_at;
	unsigned long loop_count;
};

static volatile sig_atomic_t g_stop;

static void handle_signal(int sig)
{
	(void)sig;
	g_stop = 1;
}

static time_t mono_now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec;
}

static int get_random_bytes(uint8_t *buf, size_t len)
{
	int fd = open("/dev/urandom", O_RDONLY);
	ssize_t n;

	if (fd < 0)
		return -1;
	n = read(fd, buf, len);
	close(fd);
	return (n == (ssize_t)len) ? 0 : -1;
}

static int set_port_up(int ioctl_fd, const char *ifname, bool up)
{
	struct ifreq ifr;

	memset(&ifr, 0, sizeof(ifr));
	snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", ifname);
	if (ioctl(ioctl_fd, SIOCGIFFLAGS, &ifr) < 0)
		return -1;

	if (up)
		ifr.ifr_flags |= IFF_UP;
	else
		ifr.ifr_flags &= ~IFF_UP;

	return ioctl(ioctl_fd, SIOCSIFFLAGS, &ifr);
}

static int refresh_port_info(int ioctl_fd, struct lbd_port *p)
{
	struct ifreq ifr;

	p->ifindex = (int)if_nametoindex(p->name);
	if (p->ifindex <= 0)
		return -1;

	memset(&ifr, 0, sizeof(ifr));
	snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", p->name);
	if (ioctl(ioctl_fd, SIOCGIFHWADDR, &ifr) < 0)
		return -1;

	memcpy(p->mac, ifr.ifr_hwaddr.sa_data, ETH_ALEN);
	return 0;
}

static void write_state(const char *path, struct lbd_port *ports, int nports,
			time_t now)
{
	char tmp[256];
	FILE *fp;
	int i;

	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	fp = fopen(tmp, "w");
	if (!fp)
		return;

	fprintf(fp, "{\"ports\":[");
	for (i = 0; i < nports; i++) {
		long rem = 0;

		if (ports[i].looped && ports[i].recover_at > now)
			rem = (long)(ports[i].recover_at - now);

		fprintf(fp, "%s{\"name\":\"%s\",\"looped\":%s,\"origin\":\"%s\","
			"\"recover_in\":%ld,\"loop_count\":%lu}",
			i ? "," : "",
			ports[i].name,
			ports[i].looped ? "true" : "false",
			ports[i].looped ? ports[i].origin : "",
			rem,
			ports[i].loop_count);
	}
	fprintf(fp, "]}\n");
	if (fclose(fp) == 0)
		rename(tmp, path);
}

static void send_probe(int sock, int ioctl_fd, struct lbd_port *p, int idx,
		       uint16_t ethertype, const uint8_t *nonce)
{
	uint8_t frame[64];
	struct ethhdr *eth = (struct ethhdr *)frame;
	struct lbd_payload *pl = (struct lbd_payload *)(frame + sizeof(*eth));
	struct sockaddr_ll sll;

	if (p->looped)
		return;
	if (refresh_port_info(ioctl_fd, p) < 0)
		return;

	memset(frame, 0, sizeof(frame));
	memset(eth->h_dest, 0xff, ETH_ALEN);
	memcpy(eth->h_source, p->mac, ETH_ALEN);
	eth->h_proto = htons(ethertype);

	memcpy(pl->magic, LBD_MAGIC, LBD_MAGIC_LEN);
	memcpy(pl->nonce, nonce, LBD_NONCE_LEN);
	pl->port_idx = htons((uint16_t)idx);

	memset(&sll, 0, sizeof(sll));
	sll.sll_family = AF_PACKET;
	sll.sll_ifindex = p->ifindex;
	sll.sll_halen = ETH_ALEN;
	memset(sll.sll_addr, 0xff, ETH_ALEN);

	(void)sendto(sock, frame, sizeof(frame), 0,
		     (struct sockaddr *)&sll, sizeof(sll));
}

int main(int argc, char **argv)
{
	struct lbd_port ports[LBD_MAX_PORTS];
	int nports = 0;
	int interval = LBD_DEFAULT_INTERVAL;
	int recovery = LBD_DEFAULT_RECOVERY;
	uint16_t ethertype = LBD_DEFAULT_ETHERTYPE;
	const char *state_file = LBD_DEFAULT_STATE_FILE;
	uint8_t nonce[2][LBD_NONCE_LEN];
	int sock, ioctl_fd, opt, i;
	time_t next_probe;

	memset(ports, 0, sizeof(ports));

	while ((opt = getopt(argc, argv, "i:t:r:e:s:")) != -1) {
		switch (opt) {
		case 'i':
			if (nports < LBD_MAX_PORTS) {
				snprintf(ports[nports].name, IFNAMSIZ, "%s", optarg);
				nports++;
			}
			break;
		case 't':
			interval = atoi(optarg);
			if (interval < 1)
				interval = 1;
			break;
		case 'r':
			recovery = atoi(optarg);
			if (recovery < 0)
				recovery = 0;
			break;
		case 'e': {
			unsigned long v = strtoul(optarg, NULL, 0);

			if (v < 0x0600 || v > 0xffff) {
				fprintf(stderr, "lbd: ethertype must be 0x0600-0xffff\n");
				return 1;
			}
			ethertype = (uint16_t)v;
			break;
		}
		case 's':
			state_file = optarg;
			break;
		default:
			fprintf(stderr, "Usage: %s -i <ifname> [-t sec] [-r sec] [-e ethertype] [-s state]\n", argv[0]);
			return 1;
		}
	}

	if (nports == 0) {
		fprintf(stderr, "lbd: at least one -i <ifname> is required\n");
		return 1;
	}

	openlog("lbd", LOG_PID | LOG_NDELAY, LOG_DAEMON);
	signal(SIGINT, handle_signal);
	signal(SIGTERM, handle_signal);

	if (get_random_bytes(nonce[0], sizeof(nonce[0])) < 0 ||
	    get_random_bytes(nonce[1], sizeof(nonce[1])) < 0) {
		syslog(LOG_ERR, "failed to read /dev/urandom");
		return 1;
	}

	sock = socket(AF_PACKET, SOCK_RAW, htons(ethertype));
	if (sock < 0) {
		syslog(LOG_ERR, "AF_PACKET socket failed: %s", strerror(errno));
		return 1;
	}

	ioctl_fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (ioctl_fd < 0) {
		syslog(LOG_ERR, "ioctl socket failed: %s", strerror(errno));
		close(sock);
		return 1;
	}

	syslog(LOG_INFO, "started on %d port(s), interval=%ds, recovery=%ds, ethertype=0x%04x",
	       nports, interval, recovery, ethertype);

	next_probe = mono_now();
	write_state(state_file, ports, nports, next_probe);

	while (!g_stop) {
		struct pollfd pfd = { .fd = sock, .events = POLLIN };
		time_t now = mono_now();
		int timeout_ms = 1000;

		if (now >= next_probe) {
			/* A new token for every round: a captured probe only works for the
			 * round it was sent in and the one after it.
			 */
			memcpy(nonce[1], nonce[0], LBD_NONCE_LEN);
			if (get_random_bytes(nonce[0], LBD_NONCE_LEN) < 0) {
				syslog(LOG_ERR, "failed to read /dev/urandom");
				break;
			}
			for (i = 0; i < nports; i++) {
				if (ports[i].looped && recovery > 0 && now >= ports[i].recover_at) {
					if (set_port_up(ioctl_fd, ports[i].name, true) == 0) {
						syslog(LOG_INFO, "recovered port %s after loop timeout",
						       ports[i].name);
						ports[i].looped = false;
						ports[i].origin[0] = '\0';
						ports[i].recover_at = 0;
					}
				}
				send_probe(sock, ioctl_fd, &ports[i], i, ethertype, nonce[0]);
			}
			write_state(state_file, ports, nports, now);
			next_probe = now + interval;
		}

		if (poll(&pfd, 1, timeout_ms) > 0 && (pfd.revents & POLLIN)) {
			uint8_t buf[256];
			struct sockaddr_ll sll;
			socklen_t slen = sizeof(sll);
			ssize_t n = recvfrom(sock, buf, sizeof(buf), 0,
					     (struct sockaddr *)&sll, &slen);

			if (n < (ssize_t)(sizeof(struct ethhdr) + sizeof(struct lbd_payload)))
				continue;
			if (sll.sll_pkttype == PACKET_OUTGOING)
				continue;

			struct lbd_payload *pl = (struct lbd_payload *)(buf + sizeof(struct ethhdr));
			if (memcmp(pl->magic, LBD_MAGIC, LBD_MAGIC_LEN) != 0)
				continue;
			if (memcmp(pl->nonce, nonce[0], LBD_NONCE_LEN) != 0 &&
			    memcmp(pl->nonce, nonce[1], LBD_NONCE_LEN) != 0)
				continue;

			for (i = 0; i < nports; i++) {
				if (ports[i].ifindex == sll.sll_ifindex && !ports[i].looped) {
					unsigned int from = ntohs(pl->port_idx);
					const char *origin = from < (unsigned int)nports ?
							     ports[from].name : "?";

					syslog(LOG_WARNING,
					       "L2 loop detected on %s (probe from %s), disabling port",
					       ports[i].name, origin);
					set_port_up(ioctl_fd, ports[i].name, false);
					ports[i].looped = true;
					snprintf(ports[i].origin, sizeof(ports[i].origin),
						 "%s", origin);
					ports[i].loop_count++;
					ports[i].recover_at = recovery > 0 ?
						(mono_now() + recovery) : 0;
					write_state(state_file, ports, nports, mono_now());
					break;
				}
			}
		}
	}

	/* Re-enable any port disabled by lbd on clean shutdown */
	for (i = 0; i < nports; i++) {
		if (ports[i].looped)
			set_port_up(ioctl_fd, ports[i].name, true);
	}
	unlink(state_file);
	close(ioctl_fd);
	close(sock);
	closelog();
	return 0;
}
