// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timex.h>
#include <sys/un.h>
#include <unistd.h>
#include "link.h"
#include "port-stats.h"

#define VEIP_PATH	"/etc/omci/veip"
#define BRIDGE_WAIT_MS	5000

static volatile sig_atomic_t stopping, trace_toggle;
static void stop_signal(int signal) { (void)signal; stopping = 1; }
static void trace_signal(int signal) { (void)signal; trace_toggle = 1; }

/*
 * Take over the state of the OMCI channel. A new generation or a change of the
 * channel starts a new session for the agent. @initial is set at start, when
 * there is no old session to end.
 */
static int import_status(struct omcid *ctx, const struct omcid_status *s, bool initial)
{
	struct omci_device *d = &ctx->engine;
	bool gen_changed = ctx->transport.generation != s->generation;
	bool channel_changed = d->channel_up != s->channel_up;

	ctx->transport.generation = s->generation;
	d->ifindex = s->ifindex;
	d->onu_id = s->onu_id;
	d->gem_port_id = s->gem_port_id;
	d->state = s->state;
	d->capabilities = s->capabilities;
	d->owner_portid = s->owner_portid;
	d->channel_up = s->channel_up;
	if (!initial && (gen_changed || channel_changed)) {
		/* Preserve the previous activation summary even during rapid flapping. */
		omcid_olt_watch_poll(&ctx->olt, omci_native_now(),
				    d->agent.mib_sync, stdout, true, true);
		omcid_olt_watch_link(&ctx->olt, d->channel_up, omci_native_now());
		ctx->have_rx_sequence = false;
		omci_agent_channel_changed(d, d->channel_up);
		return omcid_checkpoint_save(ctx);
	}
	return 0;
}

static int apply_config(struct omcid *ctx, const struct omcid_config *config)
{
	u16 key;
	int ret;

	/* Force/profile are applied last, after identity and the UNI model. */
	for (key = 1; key <= OMCI_CONFIG_MAX; key++) {
		if (!config->present[key] || key == OMCI_CONFIG_OLT_PROFILE ||
		    key == OMCI_CONFIG_OLT_PROFILE_FORCE)
			continue;
		ret = omci_agent_config_set_source(&ctx->engine, key, config->value[key],
						  config->len[key], config->source[key]);
		if (ret || ctx->error)
			goto fail;
	}
	for (key = OMCI_CONFIG_OLT_PROFILE; key <= OMCI_CONFIG_OLT_PROFILE_FORCE; key++) {
		if (!config->present[key])
			continue;
		ret = omci_agent_config_set_source(&ctx->engine, key, config->value[key],
						  config->len[key], config->source[key]);
		if (ret || ctx->error)
			goto fail;
	}
	return 0;
fail:
	fprintf(stderr, "omcid: kernel config key %u (%u bytes, source %u) rejected\n",
		key, config->len[key], config->source[key]);
	return ret ? ret : ctx->error;
}

/* A value that the kernel does not have keeps the default of the engine. */
static void import_identity(struct omci_identity *identity, const struct omcid_config *config)
{
	const struct {
		void *value;
		size_t len;
		u16 key;
		u32 valid;
	} fields[] = {
		{ identity->serial_number, 8, OMCI_CONFIG_SERIAL_NUMBER, OMCI_IDENTITY_F_SERIAL_NUMBER },
		{ identity->vendor_id, 4, OMCI_CONFIG_VENDOR_ID, OMCI_IDENTITY_F_VENDOR_ID },
		{ identity->password, 10, OMCI_CONFIG_PASSWORD, OMCI_IDENTITY_F_PASSWORD },
		{ identity->version, OMCI_HARDWARE_VERSION_LEN, OMCI_CONFIG_HARDWARE_VERSION,
		  OMCI_IDENTITY_F_VERSION },
		{ identity->equipment_id, OMCI_OLT_EQUIPMENT_ID_LEN, OMCI_CONFIG_EQUIPMENT_ID,
		  OMCI_IDENTITY_F_EQUIPMENT_ID },
	};
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(fields); i++) {
		if (!config->present[fields[i].key])
			continue;
		memcpy(fields[i].value, config->value[fields[i].key], fields[i].len);
		identity->valid |= fields[i].valid;
	}
}

/*
 * Open the control socket. A socket that is left over from a daemon that is
 * gone refuses connections and is replaced. One that answers belongs to a
 * running daemon and is left alone, as is anything that is not our socket.
 */
static int listener_open(const char *path)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	struct stat st;
	int fd, ret;

	if (strlen(path) >= sizeof(addr.sun_path))
		return -ENAMETOOLONG;
	strcpy(addr.sun_path, path);
	fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0)
		return -errno;
	if (!lstat(path, &st)) {
		int probe;

		if (!S_ISSOCK(st.st_mode) || st.st_uid != geteuid()) {
			ret = -EPERM;
			goto fail;
		}
		probe = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
		if (probe < 0) {
			ret = -errno;
			goto fail;
		}
		ret = connect(probe, (void *)&addr, sizeof(addr));
		ret = ret ? -errno : -EADDRINUSE;
		close(probe);
		if (ret != -ECONNREFUSED)
			goto fail;
		if (unlink(path)) {
			ret = -errno;
			goto fail;
		}
	} else if (errno != ENOENT) {
		ret = -errno;
		goto fail;
	}
	if (bind(fd, (void *)&addr, sizeof(addr))) {
		ret = -errno;
		goto fail;
	}
	if (chmod(path, 0600) || listen(fd, 8)) {
		ret = -errno;
		unlink(path);
		goto fail;
	}
	return fd;
fail:
	close(fd);
	return ret;
}

/*
 * Answer one request on the control socket. The loop serves the OLT as well, so
 * a client that sends nothing is given up after 200 ms.
 */
static void control_client(struct omcid *ctx, int listener)
{
	struct omcid_message request, reply;
	struct ucred peer;
	struct timeval timeout = { .tv_usec = 200000 };
	socklen_t size = sizeof(peer);
	struct nlmsghdr *n = (void *)request.data;
	int fd, ret;
	ssize_t len;

	fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
	if (fd < 0)
		return;
	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) || peer.uid != 0 ||
	    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)))
		goto out;
	len = recv(fd, request.data, sizeof(request.data), MSG_TRUNC);
	if (len < (ssize_t)(NLMSG_HDRLEN + GENL_HDRLEN) || len > (ssize_t)sizeof(request.data) ||
	    n->nlmsg_len != (size_t)len)
		goto out;
	request.len = len;
	ret = omcid_control(ctx, n, &reply);
	if (ret) {
		struct nlmsghdr *error_header = (void *)reply.data;
		struct nlmsgerr *error = (void *)(reply.data + NLMSG_HDRLEN);

		memset(&reply, 0, sizeof(reply));
		reply.len = NLMSG_LENGTH(sizeof(*error));
		error_header->nlmsg_len = reply.len;
		error_header->nlmsg_seq = n->nlmsg_seq;
		error_header->nlmsg_type = NLMSG_ERROR;
		error->error = ret;
		error->msg = *n;
	}
	(void)send(fd, reply.data, reply.len, MSG_NOSIGNAL);
out:
	close(fd);
}

/*
 * Handle a message from the kernel: a change of state or an OMCI message.
 *
 * An OMCI message can be older or newer than the session that is known here,
 * because the two arrive independently. An old one is dropped. For a newer one
 * the state is read again first.
 */
static int handle_record(struct omcid *ctx, const struct nlmsghdr *n)
{
	struct omcid_status status;
	struct omcid_record r;
	int ret = omcid_link_decode(ctx, n, &r);

	if (ret || r.type == OMCID_RECORD_IGNORE)
		return ret;
	if (r.type == OMCID_RECORD_STATUS) {
		ret = import_status(ctx, &r.status, false);
		if (ret)
			return ret;
		if (r.resources && ctx->engine.channel_up) {
			ret = omci_device_reconcile_services(&ctx->engine);
			if (!ret && ctx->engine.agent.enabled)
				ret = omci_device_resume_retained(&ctx->engine);
			return ret == -ENODATA ? 0 : ret;
		}
		return 0;
	}
	if (r.generation != ctx->transport.generation) {
		if ((s32)(r.generation - ctx->transport.generation) > 0 && ctx->transport.fd > 0) {
			ret = omcid_link_status(ctx, &status);
			if (!ret)
				ret = import_status(ctx, &status, false);
			if (ret)
				return ret;
		}
		if (r.generation != ctx->transport.generation || !ctx->engine.channel_up)
			return 0;
	}
	if (!ctx->engine.channel_up)
		return 0;
	if (r.len > OMCI_MAX_PDU_LEN)
		return -EBADMSG;
	/* Loss means the daemon cannot certify its authoritative transaction state. */
	if (ctx->have_rx_sequence && r.sequence != ctx->last_rx_sequence + 1)
		return -ENOBUFS;
	ctx->have_rx_sequence = true;
	ctx->last_rx_sequence = r.sequence;
	omcid_trace(ctx, "rx", r.sequence, r.flags, r.pdu, r.len);
	omcid_olt_watch_rx(&ctx->olt, r.pdu, r.len, omci_native_now());
	ret = omci_native_receive(&ctx->engine, r.pdu, r.len);
	if (ret == -EINVAL || ret == -EMSGSIZE || ret == -EPROTO) {
		ctx->engine.rx_dropped++;
		return 0;
	}
	return ret;
}

/*
 * Bring the agent into the session described by @status after the old one ended
 * in the middle of a request, and install the services again.
 */
static int recover_status(struct omcid *ctx, const struct omcid_status *status)
{
	u32 previous = ctx->transport.generation;
	int ret;

	/* Never retry an old OLT transaction against a newly ranged session. */
	ctx->error = 0;
	ret = import_status(ctx, status, false);
	if (ret || ctx->error)
		return ret ? ret : ctx->error;
	if (ctx->transport.generation == previous) {
		/* A prior attempt may have imported this generation before replay failed. */
		ctx->have_rx_sequence = false;
		omci_agent_channel_changed(&ctx->engine, ctx->engine.channel_up);
		if (ctx->error)
			return ctx->error;
	}
	ret = omcid_retry_identity(ctx);
	if (ret)
		return ret;
	if (ctx->engine.channel_up && ctx->engine.agent.enabled) {
		ret = omci_device_resume_retained(&ctx->engine);
		if (ret && ret != -ENODATA)
			return ret;
		if (ctx->error)
			return ctx->error;
	}
	return omcid_checkpoint_save(ctx);
}

/*
 * The session can end again during the recovery. Try a few times before giving
 * up.
 */
static int recover_session(struct omcid *ctx)
{
	struct omcid_status status;
	unsigned int attempt;
	int ret;

	for (attempt = 0; attempt < 4; attempt++) {
		ret = omcid_link_status(ctx, &status);
		if (ret)
			return ret;
		ret = recover_status(ctx, &status);
		if (ret != -ESTALE)
			return ret;
	}
	return -ESTALE;
}

/*
 * Remember the entity ID that the OLT uses for the VEIP. It has to be in the
 * MIB before the OLT asks for it, which only a value from the last time can
 * achieve.
 */
static void save_veip(struct omcid *ctx)
{
	u16 entity = ctx->engine.agent.veip_learned;
	int ret;

	if (!entity || entity == ctx->veip_saved)
		return;
	/* Also after an error, so as not to write to a failing flash again. */
	ctx->veip_saved = entity;
	ret = omcid_veip_save(VEIP_PATH, entity);
	if (ret)
		fprintf(stderr, "omcid: cannot save the ME ID of the VEIP: %s\n",
			strerror(-ret));
}

/*
 * Serve the kernel, the control socket and the timers of the agent until there
 * is an error or a signal. An ended session (-ESTALE) is the one error that is
 * handled here. With any other, the state of the hardware is unknown and the
 * daemon ends.
 */
static int loop(struct omcid *ctx, int listener)
{
	while (!stopping) {
		struct pollfd fds[3] = { { .fd = ctx->transport.fd, .events = POLLIN },
			{ .fd = listener, .events = POLLIN } };
		struct delayed_work *timers[] = { &ctx->engine.agent.alarm_work,
			&ctx->engine.agent.pm_work, &ctx->engine.agent.reboot_work };
		int timeout = -1, ret;
		unsigned int i;
		long left;

		if (ctx->error == -ESTALE) {
			ret = recover_session(ctx);
			if (ret)
				return ret;
		}
		if (ctx->error)
			break;
		if (trace_toggle) {
			trace_toggle = 0;
			omcid_trace_toggle(ctx);
		}
		omci_native_timers(&ctx->engine);
		if (ctx->error)
			continue;
		save_veip(ctx);
		if (omcid_mcast_update(&ctx->mcast, &ctx->engine.agent) == -EAGAIN)
			timeout = BRIDGE_WAIT_MS;
		fds[2] = (struct pollfd) { .fd = ctx->mcast.fd, .events = POLLIN };
		for (i = 0; i < ARRAY_SIZE(timers); i++) {
			if (!timers[i]->pending)
				continue;
			left = (long)(timers[i]->due - jiffies);
			if (left < 0)
				left = 0;
			if (timeout < 0 || left < timeout)
				timeout = left;
		}
		left = omcid_olt_watch_poll(&ctx->olt, omci_native_now(),
					    ctx->engine.agent.mib_sync, stdout, true, false);
		if (left >= 0 && (timeout < 0 || left < timeout))
			timeout = left;
		/* Never while a request waits: that is what the deferral is for. */
		left = ctx->transport.count ? -1 :
		       omcid_checkpoint_poll(ctx, omci_native_now());
		if (ctx->error)
			continue;
		if (left >= 0 && (timeout < 0 || left < timeout))
			timeout = left;
		if (ctx->transport.count)
			timeout = 0;
		ret = poll(fds, ARRAY_SIZE(fds), timeout);
		if (ret < 0) {
			if (errno == EINTR)
				continue;
			return -errno;
		}
		if (ctx->transport.count || (fds[0].revents & POLLIN)) {
			struct omcid_message message;
			struct nlmsghdr *n;
			int left;

			ret = omcid_transport_next(&ctx->transport, &message, 0);
			if (ret)
				return ret;
			left = message.len;
			for (n = (void *)message.data; NLMSG_OK(n, left); n = NLMSG_NEXT(n, left)) {
				ret = handle_record(ctx, n);
				if (ret == -ESTALE || (!ret && ctx->error == -ESTALE)) {
					ctx->error = -ESTALE;
					ret = recover_session(ctx);
				}
				if (ret)
					return ret;
			}
			if (left)
				return -EBADMSG;
		}
		if (fds[2].revents)
			omcid_mcast_joined(&ctx->mcast);
		if (!ctx->transport.count && !ctx->error && (fds[1].revents & POLLIN))
			control_client(ctx, listener);
		if ((fds[0].revents | fds[1].revents) & (POLLERR | POLLHUP | POLLNVAL))
			return -EIO;
	}
	return ctx->error;
}

/*
 * Save the state first. Without it the OLT would find an ONU that has forgotten
 * the transaction that asked for the reboot.
 */
static void reboot_request(struct omci_device *odev)
{
	struct omcid *ctx = odev->priv;

	if (omcid_checkpoint_save(ctx)) {
		ctx->error = -EIO;
		return;
	}
	execl("/sbin/reboot", "reboot", (char *)NULL);
	ctx->error = -errno;
}

/*
 * Set the clock from the OLT, for an ONU that cannot reach an NTP server. NTP
 * is more exact, so a clock that it keeps stays as it is. An OLT with a wrong
 * clock must not move this one far back or years ahead.
 */
static void set_time_request(struct omci_device *odev, time_t time)
{
	struct timespec now, new = { .tv_sec = time };
	struct timex timex = {};
	s64 offset;

	if (adjtimex(&timex) >= 0 && !(timex.status & STA_UNSYNC))
		return;
	if (clock_gettime(CLOCK_REALTIME, &now))
		return;
	offset = (s64)time - now.tv_sec;
	if (llabs(offset) < 2 || offset < -86400 || offset > 5LL * 365 * 86400)
		return;
	if (clock_settime(CLOCK_REALTIME, &new))
		fprintf(stderr, "omcid: cannot set the clock: %s\n", strerror(errno));
	else
		fprintf(stderr, "omcid: clock set from the OLT, %+lld s\n", (long long)offset);
}

/*
 * Only one daemon may use a checkpoint. The lock goes with the process, so it
 * needs no cleaning up after a crash.
 */
static int checkpoint_lock(const char *path)
{
	char lock[256];
	struct stat st;
	int fd;

	if (strncmp(path, "/tmp/", 5) || strstr(path, "/../") ||
	    snprintf(lock, sizeof(lock), "%s.lock", path) >= (int)sizeof(lock))
		return -EINVAL;
	fd = open(lock, O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0)
		return -errno;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
	    (st.st_mode & 0777) != 0600 || flock(fd, LOCK_EX | LOCK_NB)) {
		close(fd);
		return -EBUSY;
	}
	return fd;
}


/*
 * OMCID_SERIAL/OMCID_PASSWORD: the identity from UCI, set as soon as omcid
 * owns the device. The environment keeps the password out of the process
 * list. The MAC ranges once it has a serial number, so this starts ranging;
 * without one it stays idle. A bad value is logged and left out.
 */
static void set_identity(struct omcid *ctx)
{
	const char *serial = getenv("OMCID_SERIAL");
	const char *password = getenv("OMCID_PASSWORD");

	if (password && *password &&
	    omci_agent_config_set(&ctx->engine, OMCI_CONFIG_PASSWORD, password,
				  strlen(password)))
		fprintf(stderr, "omcid: invalid registration password, not set\n");
	if (serial && *serial &&
	    omci_agent_config_set(&ctx->engine, OMCI_CONFIG_SERIAL_NUMBER, serial,
				  strlen(serial)))
		fprintf(stderr, "omcid: invalid serial number \"%s\", not set\n", serial);
}

/*
 * OMCID_VLAN_MAP: "100:10" gives VLAN 100 of the network the ID 10 on the LAN.
 */
static int parse_vlan_map(struct omcid *ctx, const char *list)
{
	unsigned int wan, lan;
	int len;

	ctx->vlan_maps = 0;
	for (list += strspn(list, " "); *list; list += len) {
		if (sscanf(list, "%u:%u %n", &wan, &lan, &len) != 2 ||
		    !wan || wan > 4094 || !lan || lan > 4094)
			return -EINVAL;
		if (ctx->vlan_maps == OMCID_VLAN_MAPS)
			return -ENOSPC;
		ctx->vlan_map[ctx->vlan_maps++] = (struct omcid_vlan_map) {
			.wan = wan, .lan = lan,
		};
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct omcid ctx = { .transport.fd = -1, .mcast.fd = -1, .restoring = true };
	struct omcid_config config = {};
	struct omcid_status status;
	const struct omci_device_ops bootstrap_ops = { .get_ani_topology = omcid_get_topology };
	const char *path = "/var/run/omcid.sock";
	char state[128];
	u32 device = 0;
	int opt, ret, listener = -1, lock = -1;
	bool initialized = false, fresh, enabled, trace = false, transmit = false;
	const char *vlan_map = getenv("OMCID_VLAN_MAP");
	const char *stage = "lock";

	while ((opt = getopt(argc, argv, "d:s:p:trh")) != -1) {
		switch (opt) {
		case 'd': {
			char *end;
			unsigned long id;

			errno = 0;
			id = strtoul(optarg, &end, 10);
			if (errno || *end || id > UINT32_MAX)
				return 2;
			device = id;
			break;
		}
		case 's':
			ctx.checkpoint = optarg;
			break;
		case 'p':
			path = optarg;
			break;
		case 't':
			trace = true;
			break;
		case 'r':
			transmit = true;
			break;
		default:
			fprintf(stderr, "Usage: omcid [-d device] [-s /tmp/state] [-p control-socket] [-t] [-r]\n");
			return opt == 'h' ? 0 : 2;
		}
	}
	if (geteuid() || optind != argc)
		return 2;
	umask(077);
	ret = omci_profiles_load_file(OMCI_OLT_PROFILES_DEFAULT_PATH);
	if (ret > 0)
		fprintf(stderr, "omcid: loaded %d custom OLT profile(s) from %s\n",
			ret, OMCI_OLT_PROFILES_DEFAULT_PATH);
	if (vlan_map && parse_vlan_map(&ctx, vlan_map))
		fprintf(stderr, "omcid: invalid VLAN map \"%s\", used up to the error\n",
			vlan_map);
	snprintf(state, sizeof(state), "/tmp/omcid-%u.state", device);
	if (!ctx.checkpoint)
		ctx.checkpoint = state;
	lock = checkpoint_lock(ctx.checkpoint);
	if (lock < 0) {
		ret = lock;
		goto out;
	}
	/* -t: record from the first PDU, so a boot's provisioning is in the trace. */
	if (trace)
		omcid_trace_toggle(&ctx);
	stage = "transport";
	ret = omcid_link_open(&ctx, device);
	if (ret)
		goto out;
	stage = "status";
	ret = omcid_link_status(&ctx, &status);
	if (!ret)
		ret = import_status(&ctx, &status, true);
	if (ret || !(ctx.engine.capabilities & OMCI_CAP_BACKEND)) {
		ret = ret ? ret : -EOPNOTSUPP;
		goto out;
	}
	if (!status.served && !access(ctx.checkpoint, F_OK)) {
		ret = -EEXIST;
		goto out;
	}
	fresh = !status.served;
	enabled = status.enabled;
	stage = "bind";
	ret = omcid_link_bind(&ctx);
	if (ret)
		goto out;
	stage = "fetch_config";
	ret = omcid_link_config(&ctx, &config);
	if (ret)
		goto out;
	ret = omcid_link_status(&ctx, &status);
	if (!ret)
		ret = import_status(&ctx, &status, true);
	if (ret)
		goto out;
	/* Handoff disables the old responder, not the requested daemon setting. */
	config.value[OMCI_CONFIG_AGENT_ENABLED][0] = enabled;
	import_identity(&ctx.identity, &config);
	ctx.parent.identity = &ctx.identity;
	ctx.parent.onu_type = config.value[OMCI_CONFIG_ONU_TYPE][0];
	ctx.parent.uni_count = config.value[OMCI_CONFIG_UNI_COUNT][0];
	ctx.parent.pots_count = config.value[OMCI_CONFIG_POTS_COUNT][0];
	ctx.parent.reboot = reboot_request;
	ctx.parent.set_time = set_time_request;
	ctx.parent.port_stats = omcid_port_stats;
	ctx.engine.parent = &ctx.parent;
	ctx.engine.priv = &ctx;
	ctx.engine.ops = &bootstrap_ops;
	ctx.engine.started = true;
	stage = "engine_init";
	ret = omci_agent_init(&ctx.engine);
	if (ret)
		goto out;
	initialized = true;
	if (!fresh) {
		stage = "checkpoint_load";
		ret = omcid_checkpoint_load(&ctx);
		/*
		 * No checkpoint at all: the previous owner died before its first
		 * save, so nothing was acknowledged to the OLT. Start a fresh MIB,
		 * as a reboot would; a damaged or mismatched one still fails.
		 */
		if (ret == -ENOENT) {
			fprintf(stderr, "omcid: no checkpoint from the previous owner, starting a fresh MIB\n");
			fresh = true;
			ret = 0;
		}
		if (ret)
			goto out;
	}
	ctx.veip_saved = omcid_veip_load(VEIP_PATH);
	if (fresh && ctx.veip_saved)
		omci_agent_restore_veip(&ctx.engine, ctx.veip_saved);
	ctx.engine.ops = &omcid_backend_ops;
	stage = "begin";
	ret = omcid_link_begin(&ctx);
	if (ret)
		goto out;
	stage = "set_uni";
	ret = ctx.engine.ops->set_uni(&ctx.engine, ctx.uni_entity,
				      ctx.uni_known ? ctx.uni_enabled : true);
	if (ret)
		goto out;
	stage = "apply_config";
	if (fresh)
		ret = apply_config(&ctx, &config);
	if (ret)
		goto out;
	stage = "resume_retained";
	if (ctx.engine.channel_up) {
		ret = omci_device_resume_retained(&ctx.engine);
		if (ret && ret != -ENODATA && ret != -EOPNOTSUPP)
			goto out;
		mod_delayed_work(NULL, &ctx.engine.agent.alarm_work, HZ);
	}
	stage = "commit";
	ret = omcid_link_commit(&ctx);
	if (ret)
		goto out;
	ctx.restoring = false;
	set_identity(&ctx);
	stage = "checkpoint_save";
	ret = omcid_checkpoint_save(&ctx);
	if (ret)
		goto out;
	stage = "listener";
	listener = listener_open(path);
	if (listener < 0) {
		ret = listener;
		goto out;
	}
	signal(SIGTERM, stop_signal);
	signal(SIGINT, stop_signal);
	signal(SIGUSR1, trace_signal);
	setvbuf(stdout, NULL, _IOLBF, 0);
	fprintf(stderr, "omcid: exclusive userspace owner ready, device %u generation %u\n",
		device, ctx.transport.generation);
	/* Before the network scripts bring up the PON interface */
	omcid_link_set_transmit(&ctx, transmit);
	stage = "loop";
	ret = loop(&ctx, listener);
	if (!ret)
		ret = omcid_checkpoint_save(&ctx);
out:
	if (listener >= 0) {
		close(listener);
		unlink(path);
	}
	if (ctx.trace)
		fclose(ctx.trace);
	/* Closing the owner leaves the kernel's userspace latch set. */
	omcid_transport_close(&ctx.transport);
	if (initialized) {
		ctx.engine.ops = &bootstrap_ops;
		omci_agent_cleanup(&ctx.engine);
	}
	if (lock >= 0)
		close(lock);
	if (ret)
		fprintf(stderr, "omcid: stopped at %s without kernel fallback: %s (%d)\n",
			stage, strerror(-ret), ret);
	return ret ? 1 : 0;
}
