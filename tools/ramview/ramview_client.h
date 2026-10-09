#ifndef RAMVIEW_CLIENT_H
#define RAMVIEW_CLIENT_H
/*
 * ramview_client.h - RAMView IPC protocol client (shared by the CLI and the
 * GUI). Connects to an app instrumented with the debug companion.
 *
 * The GUI uses a non-blocking demux (rv_drain) instead of request/response
 * reads: every complete message received from the app is routed to a per-type
 * mailbox slot rather than being discarded, so a slow RESP_TREE is never lost
 * to an interleaved metrics poll, and no read ever blocks the render loop.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "ramcast/internal/ipc_proto.h"

/* --- Connection (non-blocking connect with a bounded wait) --- *
 * The IPC server is single-connection: accept() can be stalled while the app
 * is busy (e.g. holding the heap lock during a map load), so a blocking
 * connect() would hang the GUI forever behind the one-slot listen backlog.
 * We put the socket in O_NONBLOCK, start connect(), then wait up to
 * CONNECT_TIMEOUT_MS for it to complete. On failure the caller retries
 * later. Returns the connected fd, or -1. */
#define CONNECT_TIMEOUT_MS 1500
static inline int rv_connect(const char *path)
{
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	int fl = fcntl(fd, F_GETFL, 0);
	fcntl(fd, F_SETFL, fl | O_NONBLOCK);

	struct sockaddr_un a;
	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	strncpy(a.sun_path, path, sizeof(a.sun_path) - 1);
	int rc = connect(fd, (struct sockaddr *)&a, sizeof(a));
	if (rc != 0 && errno != EINPROGRESS) {
		close(fd);
		return -1;
	}
	if (rc != 0) {
		struct pollfd p = { fd, POLLOUT, 0 };
		int pr = poll(&p, 1, CONNECT_TIMEOUT_MS);
		if (pr <= 0) {
			close(fd);
			return -1;
		}
		int soerr = 0; socklen_t sl = sizeof(soerr);
		if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) != 0 || soerr != 0) {
			close(fd);
			return -1;
		}
	}
	/* The CLI expects a blocking fd (rv_recv_type), while the GUI sets its own
 * O_NONBLOCK right after connect. Restore the original flags so callers keep
 * the semantics they rely on. */
	fcntl(fd, F_SETFL, fl);
	return fd;
}

/* --- Sending a request --- *
 * Returns 0 on success. -1 means a real error/disconnect. Returns +1 when
 * the socket is non-blocking and the send would block (EAGAIN): the caller
 * should retry the request later, it is NOT a disconnect. */
static inline int rv_send(int fd, uint8_t type, const void *payload, size_t plen)
{
	uint8_t hdr[RC_IPC_HEADER_SIZE];
	uint32_t magic = RC_IPC_MAGIC, len = (uint32_t)plen, seq = 1;
	uint16_t ver = RC_IPC_PROTO_VERSION, flags = RC_IPC_FLAG_REQUEST;
	memcpy(hdr + 0,  &magic, 4);
	memcpy(hdr + 4,  &ver, 2);
	memcpy(hdr + 6,  &flags, 2);
	memcpy(hdr + 8,  &len, 4);
	memcpy(hdr + 12, &type, 1);
	memcpy(hdr + 13, &seq, 4);
	ssize_t w = write(fd, hdr, RC_IPC_HEADER_SIZE);
	if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 1;
	if (w != RC_IPC_HEADER_SIZE) return -1;
	if (plen) {
		w = write(fd, payload, plen);
		if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 1;
		if (w != (ssize_t)plen) return -1;
	}
	return 0;
}

/* --- Blocking receive (CLI): reads until it gets the desired `want`.
 * Returns payload len (>0), or -1 on error/disconnect. --- */
static inline int rv_recv_type(int fd, uint8_t want, void *payload, size_t max)
{
	for (int tries = 0; tries < 1000; tries++) {
		uint8_t hdr[RC_IPC_HEADER_SIZE];
		size_t got = 0;
		while (got < sizeof(hdr)) {
			ssize_t r = read(fd, hdr + got, sizeof(hdr) - got);
			if (r <= 0) return -1;
			got += (size_t)r;
		}
		uint32_t magic, len, seq; uint16_t ver, flags; uint8_t t;
		memcpy(&magic, hdr + 0, 4);
		memcpy(&ver,  hdr + 4, 2);
		memcpy(&flags, hdr + 6, 2);
		memcpy(&len,  hdr + 8, 4);
		memcpy(&t,    hdr + 12, 1);
		memcpy(&seq,  hdr + 13, 4);
		if (magic != RC_IPC_MAGIC || ver != RC_IPC_PROTO_VERSION) return -1;
		if (len > max) return -1;
		size_t pg = 0;
		while (pg < len) {
			ssize_t r = read(fd, (uint8_t *)payload + pg, len - pg);
			if (r <= 0) return -1;
			pg += (size_t)r;
		}
		if (t == want) return (int)len;
	}
	return -1;
}

/* --- GUI non-blocking demux mailbox --------------------------------
 * rv_mailbox_t holds one slot per interesting response type. Every slot is
 * large enough for the biggest response (the tree); small responses are
 * stored at the start of their slot. `rv_drain` is called once per render
 * frame; it reads all bytes currently available (O_NONBLOCK) from the socket
 * into a persistent accumulation buffer and, for every complete message
 * found, copies its payload into the matching slot. Messages that do not map
 * to a slot are skipped (their bytes are still consumed). It never blocks.
 *
 * Returns: 1 if any slot was updated, 0 if nothing arrived yet, -1 on error
 * or disconnect (caller should close and schedule a reconnect). --- */
#define RV_SLOT_NONE    0u
#define RV_SLOT_PONG    (1u << 0)
#define RV_SLOT_METRICS (1u << 1)
#define RV_SLOT_TREE    (1u << 2)
#define RV_SLOT_LEAK    (1u << 3)
#define RV_SLOT_CHECK   (1u << 4)
#define RV_SLOT_ACK     (1u << 5)

#define RV_SLOT_MAX (RC_IPC_TREE_MAXNODES * sizeof(ramcast_ipc_node_t) \
                     + RC_IPC_TREE_STRPOOL)

typedef struct rv_slot_s {
	uint8_t  valid;
	uint32_t len;                 /* payload length stored */
	uint8_t  data[RV_SLOT_MAX];
} rv_slot_t;

typedef struct rv_mailbox_s {
	rv_slot_t pong, metrics, tree, leak, check, ack;
	uint8_t  dirty;               /* any slot updated by last rv_drain */
} rv_mailbox_t;

#define RV_MAILBOX_BUF 65536
static uint8_t rv_mbuf[RV_MAILBOX_BUF];
static size_t  rv_mgot = 0, rv_mpos = 0;

static inline rv_slot_t *rv_slot_for(rv_mailbox_t *mb, uint8_t type)
{
	switch (type) {
	case RC_IPC_RESP_PONG:    return &mb->pong;
	case RC_IPC_RESP_METRICS: return &mb->metrics;
	case RC_IPC_RESP_TREE:    return &mb->tree;
	case RC_IPC_RESP_LEAK:    return &mb->leak;
	case RC_IPC_RESP_CHECK:   return &mb->check;
	case RC_IPC_RESP_ACK:     return &mb->ack;
	default:                  return NULL;
	}
}

static inline void rv_mailbox_clear(rv_mailbox_t *mb)
{
	memset(mb, 0, sizeof(*mb));
}

/* Full stream reset: mailbox + accumulation buffer. Call on every
 * (re)connect and manual reconnect so a previous connection cut
 * mid-message cannot poison the next one with stale bytes (which used
 * to surface as an instant magic-mismatch -> reconnect loop). */
static inline void rv_stream_reset(rv_mailbox_t *mb)
{
	memset(mb, 0, sizeof(*mb));
	rv_mgot = rv_mpos = 0;
}

static inline int rv_drain(int fd, rv_mailbox_t *mb)
{
	if (fd < 0) return -1;
	mb->dirty = 0;

	/* Compact the accumulation buffer if the consumed prefix is large. */
	if (rv_mgot == sizeof(rv_mbuf) && rv_mpos > 0) {
		size_t left = rv_mgot - rv_mpos;
		memmove(rv_mbuf, rv_mbuf + rv_mpos, left);
		rv_mgot = left;
		rv_mpos = 0;
	}

	/* Consume everything available now (non-blocking read). */
	int grew = 0;
	for (;;) {
		ssize_t r = read(fd, rv_mbuf + rv_mgot, sizeof(rv_mbuf) - rv_mgot);
		if (r < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) break;
			return -1;                          /* real error */
		}
		if (r == 0) return -1;                  /* EOF / reset */
		rv_mgot += (size_t)r;
		grew = 1;
	}

	if (!grew && rv_mgot == rv_mpos) return 0;  /* nothing new */

	/* Parse complete messages and route them to their slot. */
	while (rv_mgot - rv_mpos >= RC_IPC_HEADER_SIZE) {
		uint32_t magic, len, seq; uint16_t ver, flags; uint8_t t;
		const uint8_t *hp = rv_mbuf + rv_mpos;
		memcpy(&magic, hp + 0, 4);
		memcpy(&ver,   hp + 4, 2);
		memcpy(&flags, hp + 6, 2);
		memcpy(&len,   hp + 8, 4);
		memcpy(&t,     hp + 12, 1);
		memcpy(&seq,   hp + 13, 4);
		if (magic != RC_IPC_MAGIC || ver != RC_IPC_PROTO_VERSION) {
			/* Desync: drop the stale bytes so the next drain (or the
			 * next connection) starts from a clean stream instead of
			 * re-parsing the same garbage forever. */
			rv_mgot = rv_mpos = 0;
			return -1;
		}
		if (len > RV_SLOT_MAX) {
			rv_mgot = rv_mpos = 0;
			return -1;
		}

		size_t msglen = RC_IPC_HEADER_SIZE + len;
		if (rv_mgot - rv_mpos < msglen)
			break;                              /* wait for the rest */

		rv_slot_t *slot = rv_slot_for(mb, t);
		if (slot) {
			memcpy(slot->data, hp + RC_IPC_HEADER_SIZE, len);
			slot->len   = len;
			slot->valid = 1;
			mb->dirty   = 1;
		}
		rv_mpos += msglen;                      /* consume (route or skip) */
	}

	/* Discard a fully-consumed prefix to avoid unbounded growth. */
	if (rv_mpos == rv_mgot) rv_mpos = rv_mgot = 0;

	return mb->dirty ? 1 : 0;
}

#endif /* RAMVIEW_CLIENT_H */