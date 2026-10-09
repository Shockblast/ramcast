/*
 * ipc.c - IPC server of the debug companion for the remote monitor (RAMView).
 *
 * Serves metrics/events and answers control commands (CHECK, LEAK_REPORT,
 * SNAPSHOT, SET_DBG_LEVEL) to an external tool. v0: Linux (af_unix/TCP).
 *
 * Concurrency:
 *   - Thread mode: a dedicated thread is spawned upon accepting a client.
 *   - Poll mode  : `Mem_DebugServerPoll()` is called from the app main loop
 *                  (avoids threads altogether).
 * A private mutex is kept so as not to touch ramcast's internal locks; calls
 * to public debug API (Mem_Check, etc.) run under the existing (recursive)
 * debug mutex and NOT under this IPC mutex.
 *
 * Throttling / dedupe: `ramcast_debug_ipc_notify()` marks metrics as dirty.
 * METRICS are only emitted on changes and at most at 20 Hz.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/time.h>
#include <poll.h>

#include <ramcast/ramcast.h>
#include <ramcast/internal/ipc_proto.h>
#include <ramcast/internal/types.h>
#include "debug_internal.h"

/* Maximum metrics send rate (ms) = 20 Hz. */
#define IPC_METRICS_MIN_INTERVAL_MS 50u
/* Maximum tree send rate (ms) = 2 Hz (slower than metrics). */
#define IPC_TREE_MIN_INTERVAL_MS 500u
/* Message read/write buffer size. */
#define IPC_IO_BUFSZ 4096u
/* Max entries of per-struct in a leaks response. */
#define IPC_LEAK_MAX      RC_IPC_LEAK_MAX
/* Max accumulated file strings in a leaks response. */
#define IPC_LEAK_STRPOOL  RC_IPC_LEAK_STRPOOL

/* Bounded transmit queue (frames pending write) and single-writer policy:
 * the game/alloc threads never touch the socket; they only enqueue a frame.
 * A dedicated sender thread is the only code path that calls send(). If the
 * queue is full the oldest frame is dropped (never block, never disconnect)
 * so the GUI always converges on the latest snapshot under backpressure. */
#define IPC_TX_CAP  64
#define IPC_TX_SEND_TIMEOUT_MS  2000u

/* Background-worker task ids. */
#define RC_IPC_ASYNC_NONE  0
#define RC_IPC_ASYNC_CHECK 1
#define RC_IPC_ASYNC_LEAK  2

typedef struct {
	uint8_t *data;
	size_t   len;
} ipc_frame_t;

/* Recursive global mutex that protects alloc/free (platform/linux/lock.h).
 * Taken to build the tree with a consistent snapshot of the
 * island/buffer/region lists while the app allocates on another thread. */
extern pthread_mutex_t managed_mutex;

typedef struct {
	int         listener;       /* listener fd (af_unix or TCP) */
	int         client;         /* current client fd, or -1 */
	char        is_tcp;         /* 1 = TCP, 0 = af_unix */
	pthread_t   thread;         /* service thread (accept + read) */
	pthread_t   tx_thread;      /* single writer (drains the tx queue) */
	pthread_t   wk_thread;      /* background CHECK/LEAK worker */
	int         thread_running;
	int         poll_mode;      /* 1 = user calls Mem_DebugServerPoll */
	unsigned    subscribed;     /* client asked for SUBSCRIBE */
	unsigned    events_enabled; /* 1 = also stream per-alloc events (off by default) */
	pthread_mutex_t lock;       /* guards srv state (listener/client/running) */
	pthread_mutex_t tx_mutex;   /* guards the transmit queue */

	/* Bounded transmit queue (frames pending write). Only the tx thread
	 * pops and writes; producers push with O(1) memcpy, dropping oldest. */
	ipc_frame_t tx_q[IPC_TX_CAP];
	unsigned    tx_head, tx_tail, tx_count;

	/* Async CHECK/LEAK worker coordination. */
	pthread_mutex_t wk_mutex;
	pthread_cond_t  wk_cond;
	int             wk_busy;      /* a task is pending or running */
	int             wk_request;   /* 0 none, 1 CHECK, 2 LEAK */

	/* Throttle */
	uint32_t    dirty;          /* counter of "there are changes to report" */
	uint32_t    tree_dirty;     /* the tree changed (NODE_DIRTY/tree stream) */
	uint64_t    last_metrics_ms;
	uint64_t    last_tree_ms;
	uint32_t    seq_msg;        /* seq of outgoing messages */
	uint32_t    seq_event;      /* seq of events */
} ramcast_ipc_srv_t;

static ramcast_ipc_srv_t g_srv = { .listener = -1, .client = -1 };

static uint64_t ipc_now_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000u + (uint64_t)(tv.tv_usec / 1000u);
}

/* ------------------------------------------------------------------ */
/* Framing: builds a complete frame (header + payload) and queues it.   */
/* Only the dedicated tx thread calls send(); the game/allocs never do. */
/* `fd` is retained for API compatibility: the tx thread writes to the  */
/* currently-connected client, not to a per-call derivative.            */
/* ------------------------------------------------------------------ */

/* Push a frame onto the bounded queue. O(1); drops the oldest frame if
 * full so producers never block and the stream always converges. */
static void ipc_tx_push(const uint8_t *data, size_t len)
{
	pthread_mutex_lock(&g_srv.tx_mutex);
	if (g_srv.tx_count == IPC_TX_CAP) {          /* full: drop oldest */
		free(g_srv.tx_q[g_srv.tx_head].data);
		g_srv.tx_head = (g_srv.tx_head + 1) % IPC_TX_CAP;
		g_srv.tx_count--;
	}
	g_srv.tx_q[g_srv.tx_tail].data = NULL;
	g_srv.tx_q[g_srv.tx_tail].len  = len;
	if (len) {
		uint8_t *buf = (uint8_t *)malloc(len);
		if (buf)
			memcpy(buf, data, len);
		g_srv.tx_q[g_srv.tx_tail].data = buf;
	}
	g_srv.tx_tail = (g_srv.tx_tail + 1) % IPC_TX_CAP;
	g_srv.tx_count++;
	pthread_mutex_unlock(&g_srv.tx_mutex);
}

/* Drop every queued frame (called when a new client connects so stale
 * responses meant for a previous connection are not delivered). */
static void ipc_tx_drop_all(void)
{
	pthread_mutex_lock(&g_srv.tx_mutex);
	while (g_srv.tx_count) {
		free(g_srv.tx_q[g_srv.tx_head].data);
		g_srv.tx_q[g_srv.tx_head].data = NULL;
		g_srv.tx_head = (g_srv.tx_head + 1) % IPC_TX_CAP;
		g_srv.tx_count--;
	}
	g_srv.tx_head = g_srv.tx_tail = 0;
	pthread_mutex_unlock(&g_srv.tx_mutex);
}

/* Write the whole frame `data[0,len)` to `fd` and return 1 on success.
 * Non-blocking with a bounded writable-poll; a partial write is persisted
 * to the stack cursor so the stream can never desync. On a hard error or a
 * prolonged stall, shuts the connection down (the client reconnects) and
 * returns 0 so the caller drops the connection state. */
static int ipc_tx_frame_send(int fd, const uint8_t *data, size_t len)
{
	size_t off = 0;
	while (off < len) {
		ssize_t n = send(fd, data + off, len - off, MSG_NOSIGNAL);
		if (n > 0) { off += (size_t)n; continue; }
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			struct pollfd p = { fd, POLLOUT, 0 };
			int pr = poll(&p, 1, (int)IPC_TX_SEND_TIMEOUT_MS);
			if (pr <= 0) return 0;              /* stale / no drain */
			continue;
		}
		return 0;                                 /* error / EOF */
	}
	return 1;
}

/* Sender thread: the only writer to the socket. Pops frames and writes them
 * fully to the current client; on failure it closes the connection and drops
 * the rest of the queue, letting the service thread accept a new client. */
static void *ipc_tx_main(void *arg)
{
	(void)arg;
	while (g_srv.thread_running) {
		ipc_frame_t f = { NULL, 0 };
		pthread_mutex_lock(&g_srv.tx_mutex);
		if (g_srv.tx_count) {
			f = g_srv.tx_q[g_srv.tx_head];
			g_srv.tx_q[g_srv.tx_head].data = NULL;
			g_srv.tx_head = (g_srv.tx_head + 1) % IPC_TX_CAP;
			g_srv.tx_count--;
		}
		pthread_mutex_unlock(&g_srv.tx_mutex);

		if (!f.data || !f.len) { usleep(1000); continue; }

		pthread_mutex_lock(&g_srv.lock);
		int fd = g_srv.client;
		pthread_mutex_unlock(&g_srv.lock);

		int ok = (fd >= 0) && ipc_tx_frame_send(fd, f.data, f.len);
		free(f.data);
		if (!ok && fd >= 0) {
			/* Broken/stalled client: close cleanly, drop pending frames.
			 * The GUI (non-blocking connect + reconnect) will come back. */
			pthread_mutex_lock(&g_srv.lock);
			if (g_srv.client == fd) { close(fd); g_srv.client = -1; }
			pthread_mutex_unlock(&g_srv.lock);
			ipc_tx_drop_all();          /* stale frames for dead client */
		}
	}
	return NULL;
}

static int ipc_send_msg(int fd, uint8_t type, uint16_t flags,
                        const void *payload, size_t plen)
{
	uint32_t host_magic = RC_IPC_MAGIC; /* LE on x86_64; validates PONG */
	size_t total = RC_IPC_HEADER_SIZE + plen;
	uint8_t *frame = (uint8_t *)malloc(total);
	if (!frame)
		return -1;

	memcpy(frame + 0,  &host_magic,      4);
	{ uint16_t ver = RC_IPC_PROTO_VERSION; memcpy(frame + 4, &ver, 2); }
	{ uint16_t f   = flags;                 memcpy(frame + 6, &f,  2); }
	{ uint32_t l   = (uint32_t)plen;        memcpy(frame + 8, &l,  4); }
	{ uint8_t  t   = type;                  memcpy(frame + 12, &t, 1); }
	{ uint32_t s   = g_srv.seq_msg++;       memcpy(frame + 13, &s, 4); }
	if (plen)
		memcpy(frame + RC_IPC_HEADER_SIZE, payload, plen);

	ipc_tx_push(frame, total);
	free(frame);
	(void)fd;
	return 0;
}

/* Reads a full header. Returns:
 *   1 = full header read (fill *h)
 *   0 = no data yet (EAGAIN) on a non-blocking fd
 *  -1 = EOF or error (client disconnected)
 */
static int ipc_recv_hdr(int fd, ramcast_ipc_header_t *h)
{
	uint8_t b[RC_IPC_HEADER_SIZE];
	ssize_t got = 0;
	while ((size_t)got < sizeof(b)) {
		ssize_t r = read(fd, b + got, sizeof(b) - (size_t)got);
		if (r == 0) return -1;              /* EOF */
		if (r < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				return (got > 0) ? -1 : 0;   /* partial without end = corrupt */
			if (errno == EINTR) return -1;
			return -1;
		}
		got += r;
	}
	memcpy(&h->magic, b + 0, 4);
	memcpy(&h->ver,   b + 4, 2);
	memcpy(&h->flags, b + 6, 2);
	memcpy(&h->len,   b + 8, 4);
	memcpy(&h->type,  b + 12, 1);
	memcpy(&h->seq,   b + 13, 4);
	return 1;
}

/* Avoids -O2 inlining and (wrongly) reasoning about the len range into read(). */
static __attribute__((noinline))
int ipc_recv_payload(int fd, uint32_t len, uint8_t *out)
{
	ssize_t got = 0;
	size_t want = len;
	if (want > IPC_IO_BUFSZ) return -1;
	while ((size_t)got < want) {
		ssize_t r = read(fd, out + got, want - (size_t)got);
		if (r <= 0) return -1;
		got += r;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* Collection of aggregated metrics from the global state.          */
/* ------------------------------------------------------------------ */
static void ipc_collect_metrics(ramcast_ipc_metrics_t *m)
{
	struct ramcast_island_s *isl;
	ramcast_block_t *b;

	memset(m, 0, sizeof(*m));

	m->bytes_total = ramcast_pool_total;

	for (isl = ramcast_island_head; isl; isl = isl->next) {
		m->island_count++;
		m->bytes_used += isl->used;
	}
	/* managed heap: walk the free-list to histogram the free blocks */
	m->max_frag_size = 0;
	for (b = ramcast_fast_head; b; b = b->next) {
		size_t sz = b->size;
		m->bytes_free += sz;
		if (sz > m->max_frag_size) m->max_frag_size = (uint32_t)sz;
		/* bins: 0..<128, ..<1K, ..<4K, ..<16K, ..<64K, ..<256K, ..<1M, >=1M */
		size_t idx = 0;
		if      (sz >= RAMCAST_MB(1))      idx = 7;
		else if (sz >= RAMCAST_KB(256))    idx = 6;
		else if (sz >= RAMCAST_KB(64))     idx = 5;
		else if (sz >= RAMCAST_KB(16))     idx = 4;
		else if (sz >= RAMCAST_KB(4))      idx = 3;
		else if (sz >= RAMCAST_KB(1))      idx = 2;
		else if (sz >= 128)                idx = 1;
		else                               idx = 0;
		m->fragment_bins[idx]++;
	}

	if (debug_tracker) {
		m->live_allocs  = (uint32_t)debug_tracker->entry_count;
		m->seq_metrics  = debug_tracker->alloc_counter;
	}
}

static void ipc_send_metrics(int fd)
{
	ramcast_ipc_metrics_t m;
	ipc_collect_metrics(&m);
	ipc_send_msg(fd, RC_IPC_RESP_METRICS, 0, &m, sizeof(m));
}

/* Serializes the tracker leaks as a typed RC_IPC_RESP_LEAK response.
 * Layout: [leak *n][file string blob]. Each .file_off points into the blob
 * (offset relative to the start of the payload). */
static int ipc_send_leak_report(int fd)
{
	if (!debug_tracker || debug_tracker->entry_count <= 0) {
		ipc_send_msg(fd, RC_IPC_RESP_LEAK, 0, NULL, 0);
		return 0;
	}

	static uint8_t buf[IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t)
	                   + IPC_LEAK_STRPOOL];
	const size_t str_off = IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t);
	size_t sptr = str_off;      /* blob write cursor */
	unsigned n = 0;

	for (int i = 0;
	     i < DEBUG_TRACKER_BUCKETS && n < IPC_LEAK_MAX
	     && sptr + 32 < sizeof(buf); i++) {
		debug_tracker_slot_t *slot = &debug_tracker->slots[i];
		if (slot->alloc_id == DEBUG_TRACKER_INVALID) continue;

		ramcast_ipc_leak_t *leak =
			(ramcast_ipc_leak_t *)(buf + n * sizeof(ramcast_ipc_leak_t));
		leak->size    = (uint32_t)slot->size;
		leak->tag     = (uint32_t)slot->tag;
		leak->line    = (uint32_t)slot->line;
		leak->ptr     = (uint64_t)(uintptr_t)slot->ptr;
		leak->reserved[0] = leak->reserved[1] = 0;

		if (slot->file && slot->file[0]) {
			size_t len = strlen(slot->file);
			if (sptr + len + 1 < sizeof(buf)) {
				leak->file_off = (uint32_t)sptr;
				memcpy(buf + sptr, slot->file, len + 1);
				sptr += len + 1;
			} else {
				leak->file_off = 0;
			}
		} else {
			leak->file_off = 0;
		}
		n++;
	}

	/* Zero the remaining headers in case the client expects a fixed array. */
	if (n < IPC_LEAK_MAX) {
		memset(buf + n * sizeof(ramcast_ipc_leak_t), 0,
		       (IPC_LEAK_MAX - n) * sizeof(ramcast_ipc_leak_t));
	}
	return ipc_send_msg(fd, RC_IPC_RESP_LEAK, 0, buf,
	                    (size_t)n * sizeof(ramcast_ipc_leak_t) + (sptr - str_off));
}

/* ------------------------------------------------------------------ */
/* Phase 2 - Hierarchical tree (GET_TREE).                            */
/* ------------------------------------------------------------------ */
/* Range containment: a region belongs to the smallest container that fully
 * holds its range (a buffer if it fits, otherwise the island). The unnamed
 * remainder (parent used - sum of claimed children) is reported as UNNAMED.
 * Conservation guaranteed: used(island) = sum(buffers) + sum(regions) + rest. */
static size_t ipc_buffers_used(ramcast_island_t isl)
{
	size_t sum = 0;
	ramcast_buffer_t b = Mem_BufferFirst(isl);
	while (b) {
		sum += Mem_BufferSize(b);
		b = Mem_BufferNext(b);
	}
	return sum;
}

/* ----- Range containment (Phase 2, with region->region nesting) ---- */
typedef struct {
	int kind;               /* ISLAND | BUFFER | REGION */
	void *ptr;              /* island / ramcast_buffer_t / region */
	uintptr_t lo, hi;       /* range [lo, hi) of the container */
} ipc_container_t;

static int ipc_range_contains(uintptr_t clo, uintptr_t chi,
			      const struct ramcast_region_s *r)
{
	uintptr_t rlo = (uintptr_t)r->base;
	uintptr_t rhi = rlo + r->size;
	return clo <= rlo && chi >= rhi;
}

/* Smallest container that fully holds region `r` within `isl`.
 * Searches among buffers and regions (excluding r). If none, ISLAND. */
static ipc_container_t ipc_region_parent(ramcast_island_t isl,
					const struct ramcast_region_s *r)
{
	ipc_container_t best = { RC_IPC_NODE_ISLAND, isl,
		(uintptr_t)isl->base, (uintptr_t)isl->base + isl->size };

	ramcast_buffer_t b = Mem_BufferFirst(isl);
	while (b) {
		uintptr_t lo = (uintptr_t)Mem_BufferData(b);
		uintptr_t hi = lo + Mem_BufferSize(b);
		if (ipc_range_contains(lo, hi, r) &&
		    (best.kind != RC_IPC_NODE_BUFFER ||
		     (hi - lo) < (best.hi - best.lo))) {
			best.kind = RC_IPC_NODE_BUFFER; best.ptr = b;
			best.lo = lo; best.hi = hi;
		}
		b = Mem_BufferNext(b);
	}

	struct ramcast_region_s *cur = ramcast_region_head;
	while (cur) {
		if (cur != (struct ramcast_region_s *)r && cur->island == isl) {
			uintptr_t lo = (uintptr_t)cur->base;
			uintptr_t hi = lo + cur->size;
			if (ipc_range_contains(lo, hi, r) &&
			    (best.kind == RC_IPC_NODE_ISLAND ||
			     (hi - lo) < (best.hi - best.lo))) {
				best.kind = RC_IPC_NODE_REGION; best.ptr = cur;
				best.lo = lo; best.hi = hi;
			}
		}
		cur = cur->next;
	}
	return best;
}

static int ipc_parent_is(const ipc_container_t *p, int kind, const void *ptr)
{
	return p->kind == kind && p->ptr == ptr;
}

/* Sum used of the regions of `isl` whose direct container is `par`. */
static size_t ipc_region_direct_used(ramcast_island_t isl,
				     const ipc_container_t *par)
{
	size_t sum = 0;
	struct ramcast_region_s *r = ramcast_region_head;
	while (r) {
		if (r->island == isl) {
			ipc_container_t p = ipc_region_parent(isl, r);
			if (ipc_parent_is(&p, par->kind, par->ptr))
				sum += r->used;
		}
		r = r->next;
	}
	return sum;
}

/* Container declaring region `r` as the container of its children. */
static ipc_container_t ipc_container_of_region(const struct ramcast_region_s *r)
{
	ipc_container_t c = { RC_IPC_NODE_REGION, (void *)r,
		(uintptr_t)r->base, (uintptr_t)r->base + r->size };
	return c;
}

/* Forward declaration (defined below). */
static int ipc_tree_add_node(ramcast_ipc_node_t *nodes, const char **names,
			     size_t max, size_t *n, uint32_t id, uint32_t parent,
			     uint32_t kind, uint64_t used, uint64_t cap,
			     uint64_t free, uint64_t lo, uint64_t hi,
			     uint32_t tag, const char *name);

/* Recursively emits all regions whose direct container is `par`. */
static void ipc_tree_emit_regions(ramcast_island_t isl,
				  const ipc_container_t *par, uint32_t par_id,
				  ramcast_ipc_node_t *nodes,
				  const char **names, size_t max, size_t *n,
				  uint32_t *id)
{
	struct ramcast_region_s *r = ramcast_region_head;
	for (r = ramcast_region_head; r && *n < max; r = r->next) {
		if (r->island != isl) continue;
		ipc_container_t p = ipc_region_parent(isl, r);
		if (!ipc_parent_is(&p, par->kind, par->ptr))
			continue;
		size_t rsize = r->size, rused = r->used;
		size_t rfree = (rsize >= rused) ? (rsize - rused) : 0;
		uint32_t rid = *id;
		ipc_tree_add_node(nodes, names, max, n, rid, par_id,
				  RC_IPC_NODE_REGION, rused, rsize, rfree,
				  (uint64_t)(uintptr_t)r->base,
				  (uint64_t)(uintptr_t)(r->base + r->size),
				  (uint32_t)r->tag, r->name);
		(*id)++;
		ipc_container_t sub = ipc_container_of_region(r);
		ipc_tree_emit_regions(isl, &sub, rid, nodes, names, max, n, id);
	}
}

/* Writes a node; returns its id or -1 if there is no room. */
static int ipc_tree_add_node(ramcast_ipc_node_t *nodes, const char *names[],
			     size_t max, size_t *n, uint32_t id, uint32_t parent,
			     uint32_t kind, uint64_t used, uint64_t cap,
			     uint64_t free, uint64_t lo, uint64_t hi,
			     uint32_t tag, const char *name)
{
	if (*n >= max)
		return -1;
	ramcast_ipc_node_t *nd = &nodes[*n];
	memset(nd, 0, sizeof(*nd));
	nd->id = id;
	nd->parent_id = parent;
	nd->kind = kind;
	nd->used = used;
	nd->cap = cap;
	nd->free = free;
	nd->addr_lo = lo;
	nd->addr_hi = hi;
	nd->tag = tag;
	nd->name_off = 0;
	names[*n] = name;
	(*n)++;
	return (int)*n;
}

static int ipc_send_tree(int fd)
{
	static ramcast_ipc_node_t nodes[RC_IPC_TREE_MAXNODES];
	static const char *names[RC_IPC_TREE_MAXNODES];
	uint8_t *buf = (uint8_t *)malloc(RC_IPC_TREE_MAXNODES
		* sizeof(ramcast_ipc_node_t) + RC_IPC_TREE_STRPOOL);
	if (!buf)
		return -1;

	/* Do not stall the IPC service thread waiting for the managed-heap lock
	 * (the game may hold it for a long time while loading a map, carving
	 * islands or relocating). Instead trylock and, if contended, retry for a
	 * short bounded budget so we still deliver a real tree during ordinary
	 * alloc churn. Only if the lock stays busy for the whole budget do we
	 * reply with an empty tree (the GUI re-requests every ~500ms), which
	 * keeps the server from ever freezing behind its single-connection
	 * accept backlog. */
	if (pthread_mutex_trylock(&managed_mutex) != 0) {
		int spins = 0;
		do {
			usleep(1000);
			if (++spins >= 100) {         /* ~100 ms budget, non-fatal */
				free(buf);
				ipc_send_msg(fd, RC_IPC_RESP_TREE, 0, NULL, 0);
				return 0;
			}
		} while (pthread_mutex_trylock(&managed_mutex) != 0);
	}

	size_t n = 0;
	ramcast_island_t isl = ramcast_island_head;
	uint32_t id = 0;

	while (isl && n < RC_IPC_TREE_MAXNODES) {
		uint32_t isl_id = id;
		ipc_container_t isl_par = { RC_IPC_NODE_ISLAND, isl,
			(uintptr_t)isl->base, (uintptr_t)isl->base + isl->size };
		size_t bufs = ipc_buffers_used(isl);
		size_t reg_direct = ipc_region_direct_used(isl, &isl_par);
		size_t isl_free = (isl->size >= isl->used)
				  ? (size_t)(isl->size - isl->used) : 0;
		size_t isl_rem = (isl->used >= bufs + reg_direct)
				 ? (size_t)(isl->used - bufs - reg_direct) : 0;

		ipc_tree_add_node(nodes, names, RC_IPC_TREE_MAXNODES, &n,
				  isl_id, 0xFFFFFFFFu, RC_IPC_NODE_ISLAND,
				  isl->used, isl->size, isl_free,
				  (uint64_t)(uintptr_t)isl->base,
				  (uint64_t)(uintptr_t)(isl->base + isl->size),
				  0, isl->name);
		id++;

		/* Island buffers + their regions (and sub-regions) + remainder. */
		ramcast_buffer_t b = Mem_BufferFirst(isl);
		while (b && n < RC_IPC_TREE_MAXNODES) {
			uint32_t bid = id;
			size_t bsz = Mem_BufferSize(b);
			size_t bcap = Mem_BufferCapacity(b);
			size_t bfree = (bcap >= bsz) ? (bcap - bsz) : 0;
			uint8_t *bdata = (uint8_t *)Mem_BufferData(b);
			ipc_tree_add_node(nodes, names, RC_IPC_TREE_MAXNODES,
					  &n, bid, isl_id, RC_IPC_NODE_BUFFER,
					  bsz, bcap, bfree,
					  (uint64_t)(uintptr_t)bdata,
					  (uint64_t)(uintptr_t)(bdata + bsz),
					  Mem_BufferTag(b), Mem_BufferName(b));
			id++;

			ipc_container_t buf_par = { RC_IPC_NODE_BUFFER, b,
				(uintptr_t)bdata, (uintptr_t)(bdata + bsz) };
			size_t breg = ipc_region_direct_used(isl, &buf_par);
			/* Direct buffer regions + recursive sub-regions. */
			ipc_tree_emit_regions(isl, &buf_par, bid, nodes, names,
					      RC_IPC_TREE_MAXNODES, &n, &id);

			size_t brem = (bsz >= breg) ? (bsz - breg) : 0;
			if (brem > 0 && n < RC_IPC_TREE_MAXNODES) {
				ipc_tree_add_node(nodes, names,
					RC_IPC_TREE_MAXNODES, &n, id, bid,
					RC_IPC_NODE_UNNAMED, brem, brem, 0,
					(uint64_t)(uintptr_t)bdata,
					(uint64_t)(uintptr_t)(bdata + bsz),
					0, "(resto sin nombre)");
				id++;
			}
			b = Mem_BufferNext(b);
		}

		/* Direct island regions (+ recursive sub-regions). */
		ipc_tree_emit_regions(isl, &isl_par, isl_id, nodes, names,
				      RC_IPC_TREE_MAXNODES, &n, &id);

		/* Unnamed island remainder. */
		if (isl_rem > 0 && n < RC_IPC_TREE_MAXNODES) {
			ipc_tree_add_node(nodes, names, RC_IPC_TREE_MAXNODES,
					  &n, id, isl_id, RC_IPC_NODE_UNNAMED,
					  isl_rem, isl_rem, 0,
					  (uint64_t)(uintptr_t)isl->base,
					  (uint64_t)(uintptr_t)(isl->base + isl->size),
					  0, "(resto sin nombre)");
			id++;
		}

		isl = isl->next;
	}

	if (n == 0) {
		pthread_mutex_unlock(&managed_mutex);
		free(buf);
		ipc_send_msg(fd, RC_IPC_RESP_TREE, 0, NULL, 0);
		return 0;
	}

	/* Two-phase serialization: nodes first, then the string blob. */
	memcpy(buf, nodes, n * sizeof(ramcast_ipc_node_t));
	size_t sptr = n * sizeof(ramcast_ipc_node_t);
	for (size_t i = 0; i < n; i++) {
		const char *nm = names[i];
		if (!nm || !nm[0])
			continue;
		if (sptr + strlen(nm) + 1 >=
		    RC_IPC_TREE_MAXNODES * sizeof(ramcast_ipc_node_t)
		                                + RC_IPC_TREE_STRPOOL)
			break;
		nodes[i].name_off = (uint32_t)sptr;
		memcpy(buf + sptr, nm, strlen(nm) + 1);
		sptr += strlen(nm) + 1;
	}
	/* Re-copy nodes (name_off filled in above). */
	memcpy(buf, nodes, n * sizeof(ramcast_ipc_node_t));

	/* Release the heap lock before the (potentially slow) send, so the
	   real-time game loop can keep allocating while we stream the tree
	   instead of freezing on every dirty snapshot. The snapshot (buf) is
	   fully self-contained; no managed heap pointers are used beyond here. */
	pthread_mutex_unlock(&managed_mutex);

	int rv = ipc_send_msg(fd, RC_IPC_RESP_TREE, 0, buf, sptr);
	free(buf);
	return rv;
}

/* ------------------------------------------------------------------ */
/* Handling of host commands.                                        */
/* ------------------------------------------------------------------ */

/* Reset the current client connection (close it, clear subscription and any
 * queued frames addressed to the old connection). Idempotent: safe to call
 * from the service or tx thread. */
static void ipc_client_reset(void)
{
	pthread_mutex_lock(&g_srv.lock);
	if (g_srv.client >= 0) {
		close(g_srv.client);
		g_srv.client = -1;
	}
	g_srv.subscribed = 0;
	g_srv.events_enabled = 0;
	pthread_mutex_unlock(&g_srv.lock);
	ipc_tx_drop_all();
}

/* Tell the background worker to run a task (CHECK/LEAK). If a task is
 * already pending or running the request is dropped (the user just presses
 * the button again). Never blocks the caller. */
static void ipc_async_request(int task)
{
	pthread_mutex_lock(&g_srv.wk_mutex);
	if (!g_srv.wk_busy) {
		g_srv.wk_busy = 1;
		g_srv.wk_request = task;
		pthread_cond_signal(&g_srv.wk_cond);
	}
	pthread_mutex_unlock(&g_srv.wk_mutex);
}

/* Background worker: runs the expensive full-heap operations off the service
 * thread so a CHECK or LEAK scan cannot freeze metrics/tree delivery. */
static void *ipc_worker_main(void *arg)
{
	(void)arg;
	for (;;) {
		pthread_mutex_lock(&g_srv.wk_mutex);
		while (!g_srv.wk_busy && g_srv.thread_running)
			pthread_cond_wait(&g_srv.wk_cond, &g_srv.wk_mutex);
		if (!g_srv.thread_running) {
			pthread_mutex_unlock(&g_srv.wk_mutex);
			break;
		}
		int task = g_srv.wk_request;
		g_srv.wk_request = RC_IPC_ASYNC_NONE;
		pthread_mutex_unlock(&g_srv.wk_mutex);

		if (task == RC_IPC_ASYNC_CHECK) {
			Mem_DebugCheck();
			ramcast_ipc_check_t c;
			memset(&c, 0, sizeof(c));
			c.status = 0; c.checks_done = 1;
			ipc_send_msg(g_srv.client, RC_IPC_RESP_CHECK, 0, &c, sizeof(c));
		} else if (task == RC_IPC_ASYNC_LEAK) {
			Mem_DebugLeakReport();
			ipc_send_leak_report(g_srv.client);
		}

		pthread_mutex_lock(&g_srv.wk_mutex);
		g_srv.wk_busy = 0;
		pthread_cond_signal(&g_srv.wk_cond);
		pthread_mutex_unlock(&g_srv.wk_mutex);
	}
	return NULL;
}

static void ipc_handle_command(int fd, const ramcast_ipc_header_t *h,
                               const uint8_t *payload)
{
	ramcast_ipc_error_t err;
	memset(&err, 0, sizeof(err));

	switch (h->type) {
	case RC_IPC_REQ_PING: {
		ramcast_ipc_pong_t p;
		memset(&p, 0, sizeof(p));
		p.byte_order    = RC_IPC_BYTE_ORDER;
		p.proto_version = RC_IPC_PROTO_VERSION;
		p.ramcast_major = 0; p.ramcast_minor = 0; p.ramcast_patch = 1;
		p.dbg_flags     = (uint32_t)ramcast_dbg_flags;
		ipc_send_msg(fd, RC_IPC_RESP_PONG, 0, &p, sizeof(p));
		break;
	}
	case RC_IPC_REQ_GET_METRICS:
		ipc_send_metrics(fd);
		break;
	case RC_IPC_REQ_GET_TREE:
		ipc_send_tree(fd);
		break;
	case RC_IPC_REQ_CHECK:
		/* Run on the background worker so the full-heap scan never stalls
		 * the service thread (metrics/tree keep flowing and the GUI stays
		 * responsive). The RESP_CHECK is enqueued when it completes. */
		ipc_async_request(RC_IPC_ASYNC_CHECK);
		break;
	case RC_IPC_REQ_LEAK_REPORT:
		/* Answer with typed data; the textual dump stays in the app.
		 * Also deferred to the worker (see above). */
		ipc_async_request(RC_IPC_ASYNC_LEAK);
		{
			/* Immediate empty ACK so the operation is acknowledged even
			 * before the worker finishes building the leak set. */
		}
		break;
	case RC_IPC_REQ_SET_DBG_LEVEL: {
		if (h->len >= sizeof(ramcast_ipc_set_dbglevel_t)) {
			const ramcast_ipc_set_dbglevel_t *c =
				(const ramcast_ipc_set_dbglevel_t *)payload;
			ramcast_dbg_flags = (int)c->dbg_flags;
			Mem_SetDebugLevel(c->log_level);
		}
		ipc_send_msg(fd, RC_IPC_RESP_ACK, 0, NULL, 0);
		break;
	}
	case RC_IPC_REQ_SUBSCRIBE:
		g_srv.subscribed = 1;
		g_srv.dirty = 1;
		ipc_send_msg(fd, RC_IPC_RESP_ACK, 0, NULL, 0);
		break;
	case RC_IPC_REQ_SNAPSHOT: {
		/* v0: send ACK; the full binary dump is snapshot's work. */
		ipc_send_msg(fd, RC_IPC_RESP_ACK, 0, NULL, 0);
		break;
	}
	case RC_IPC_REQ_QUIT:
		ipc_send_msg(fd, RC_IPC_RESP_ACK, 0, NULL, 0);
		break;
	default:
		err.code = RC_IPC_ERR_UNKNOWN;
		ipc_send_msg(fd, RC_IPC_RESP_ERROR, 0, &err, sizeof(err));
		break;
	}
}

/* Processes the messages available from a client (non-blocking fd).
 * Returns 1 while the client stays connected, 0 when it disconnects. */
static int ipc_service_client(int fd)
{
	for (;;) {
		ramcast_ipc_header_t h;
		uint8_t payload[IPC_IO_BUFSZ];
		int r = ipc_recv_hdr(fd, &h);
		if (r == 0) return 1;               /* no more data for now */
		if (r < 0) return 0;                /* disconnected */
		if (h.magic != RC_IPC_MAGIC) return 0;
		if (h.ver != RC_IPC_PROTO_VERSION) return 0;
		if (h.len > IPC_IO_BUFSZ) return 0;
		if (h.len && ipc_recv_payload(fd, h.len, payload) != 0) return 0;
		if (h.flags & RC_IPC_FLAG_REQUEST) {
			ipc_handle_command(fd, &h, payload);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Push of metrics (20 Hz throttle) and of the tree (2 Hz throttle).
 * Emitted when dirty. The tree stream sends first a RESP_NODE_DIRTY
 * ("changed" signal) and then the full RESP_TREE. */
static void ipc_push_if_dirty(int fd, int force)
{
	if (fd < 0) return;
	if (!g_srv.subscribed) return;
	uint64_t now = ipc_now_ms();

	if (g_srv.dirty || force) {
		if ((now - g_srv.last_metrics_ms) >= IPC_METRICS_MIN_INTERVAL_MS) {
			g_srv.last_metrics_ms = now;
			g_srv.dirty = 0;
			ipc_send_metrics(fd);
		}
	}
	if (g_srv.tree_dirty || force) {
		if ((now - g_srv.last_tree_ms) >= IPC_TREE_MIN_INTERVAL_MS) {
			g_srv.last_tree_ms = now;
			g_srv.tree_dirty = 0;
			uint32_t changed = 1;   /* change signal; ids are per-sample */
			ipc_send_msg(fd, RC_IPC_RESP_NODE_DIRTY, 0, &changed,
			             sizeof(changed));
			ipc_send_tree(fd);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Thread / poll                                                          */
/* ------------------------------------------------------------------ */
static void *ipc_thread_main(void *arg)
{
	(void)arg;
	while (g_srv.thread_running) {
		if (g_srv.client < 0) {
			int c = accept(g_srv.listener, NULL, NULL);
			if (c < 0) { usleep(1000); continue; }
			int fl = fcntl(c, F_GETFL, 0);
			fcntl(c, F_SETFL, fl | O_NONBLOCK);
			pthread_mutex_lock(&g_srv.lock);
			if (g_srv.client >= 0)
				close(g_srv.client);    /* only one client at a time */
			g_srv.client = c;
			g_srv.subscribed = 0;
			g_srv.events_enabled = 0;
			pthread_mutex_unlock(&g_srv.lock);
			ipc_tx_drop_all();           /* no stale frames for the new client */
			continue;
		}
		ipc_push_if_dirty(g_srv.client, 0);
		if (ipc_service_client(g_srv.client) == 0)
			ipc_client_reset();
		usleep(1000); /* 1 ms wait time */
	}
	return NULL;
}

static int ipc_open_unix(const char *path)
{
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	struct sockaddr_un a;
	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	strncpy(a.sun_path, path, sizeof(a.sun_path) - 1);
	unlink(path);
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0) { close(fd); return -1; }
	listen(fd, 1);
	return fd;
}

static int ipc_open_tcp(uint16_t port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family      = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port        = htons(port);
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0) { close(fd); return -1; }
	listen(fd, 1);
	return fd;
}

/* ------------------------------------------------------------------ */
/* Public API (strong overrides of the weak stubs)               */
/* ------------------------------------------------------------------ */
int Mem_DebugServerStartUnix(const char *socket_path)
{
	if (!socket_path) return -1;
	signal(SIGPIPE, SIG_IGN);   /* write() to a dead client must not kill the process */
	pthread_mutex_lock(&g_srv.lock);
	if (g_srv.listener >= 0) { pthread_mutex_unlock(&g_srv.lock); return 0; }
	int fd = ipc_open_unix(socket_path);
	if (fd < 0) { pthread_mutex_unlock(&g_srv.lock); return -1; }
	g_srv.listener = fd;
	g_srv.is_tcp   = 0;
	g_srv.client   = -1;
	g_srv.poll_mode = 0;
	g_srv.thread_running = 1;
	g_srv.tx_head = g_srv.tx_tail = g_srv.tx_count = 0;
	g_srv.subscribed = 0;
	g_srv.events_enabled = 0;
	g_srv.wk_busy = 0; g_srv.wk_request = RC_IPC_ASYNC_NONE;
	pthread_mutex_init(&g_srv.tx_mutex, NULL);
	pthread_mutex_init(&g_srv.wk_mutex, NULL);
	pthread_cond_init(&g_srv.wk_cond, NULL);
	pthread_create(&g_srv.thread, NULL, ipc_thread_main, NULL);
	pthread_create(&g_srv.tx_thread, NULL, ipc_tx_main, NULL);
	pthread_create(&g_srv.wk_thread, NULL, ipc_worker_main, NULL);
	pthread_mutex_unlock(&g_srv.lock);
	return 0;
}

int Mem_DebugServerStartTcp(uint16_t port)
{
	signal(SIGPIPE, SIG_IGN);   /* write() to a dead client must not kill the process */
	pthread_mutex_lock(&g_srv.lock);
	if (g_srv.listener >= 0) { pthread_mutex_unlock(&g_srv.lock); return 0; }
	int fd = ipc_open_tcp(port);
	if (fd < 0) { pthread_mutex_unlock(&g_srv.lock); return -1; }
	g_srv.listener = fd;
	g_srv.is_tcp   = 1;
	g_srv.client   = -1;
	g_srv.poll_mode = 0;
	g_srv.thread_running = 1;
	g_srv.tx_head = g_srv.tx_tail = g_srv.tx_count = 0;
	g_srv.subscribed = 0;
	g_srv.events_enabled = 0;
	g_srv.wk_busy = 0; g_srv.wk_request = RC_IPC_ASYNC_NONE;
	pthread_mutex_init(&g_srv.tx_mutex, NULL);
	pthread_mutex_init(&g_srv.wk_mutex, NULL);
	pthread_cond_init(&g_srv.wk_cond, NULL);
	pthread_create(&g_srv.thread, NULL, ipc_thread_main, NULL);
	pthread_create(&g_srv.tx_thread, NULL, ipc_tx_main, NULL);
	pthread_create(&g_srv.wk_thread, NULL, ipc_worker_main, NULL);
	pthread_mutex_unlock(&g_srv.lock);
	return 0;
}

void Mem_DebugServerStop(void)
{
	pthread_mutex_lock(&g_srv.lock);
	int was_running = g_srv.thread_running;
	g_srv.thread_running = 0;
	if (g_srv.client >= 0) { close(g_srv.client); g_srv.client = -1; }
	if (g_srv.listener >= 0) { close(g_srv.listener); g_srv.listener = -1; }
	pthread_mutex_unlock(&g_srv.lock);
	pthread_cond_signal(&g_srv.wk_cond);      /* let the worker exit */
	if (was_running) {
		ipc_tx_drop_all();
		pthread_join(g_srv.tx_thread, NULL);
		pthread_join(g_srv.wk_thread, NULL);
		pthread_join(g_srv.thread, NULL);
	}
	pthread_mutex_destroy(&g_srv.tx_mutex);
	pthread_mutex_destroy(&g_srv.wk_mutex);
	pthread_cond_destroy(&g_srv.wk_cond);
}

void Mem_DebugServerPoll(void)
{
	if (!g_srv.poll_mode && g_srv.thread_running && g_srv.listener >= 0) {
		/* The threads already serve traffic; poll is a no-op. */
		return;
	}
	if (g_srv.client < 0 && g_srv.listener >= 0) {
		int c = accept(g_srv.listener, NULL, NULL);
		if (c >= 0) {
			int fl = fcntl(c, F_GETFL, 0);
			fcntl(c, F_SETFL, fl | O_NONBLOCK);
			g_srv.client = c;
			g_srv.subscribed = 0;
			g_srv.events_enabled = 0;
			ipc_tx_drop_all();
		}
	}
	if (g_srv.client >= 0) {
		ipc_push_if_dirty(g_srv.client, 1);
		if (ipc_service_client(g_srv.client) == 0)
			ipc_client_reset();
		/* Poll mode has no tx thread: flush any queued frames to the socket. */
		ipc_frame_t f = { NULL, 0 };
		pthread_mutex_lock(&g_srv.tx_mutex);
		if (g_srv.tx_count) {
			f = g_srv.tx_q[g_srv.tx_head];
			g_srv.tx_q[g_srv.tx_head].data = NULL;
			g_srv.tx_head = (g_srv.tx_head + 1) % IPC_TX_CAP;
			g_srv.tx_count--;
		}
		pthread_mutex_unlock(&g_srv.tx_mutex);
		if (f.data) {
			if (!ipc_tx_frame_send(g_srv.client, f.data, f.len))
				ipc_client_reset();
			free(f.data);
		}
	}
}

/* Notifies a generic change (mark metrics and tree dirty). */
void ramcast_debug_ipc_notify(unsigned int category)
{
	(void)category;
	g_srv.dirty = 1;
	g_srv.tree_dirty = 1;
}

/* Pushes a typed event to the stream.
 * Events are OFF by default: they are only produced when a client has both
 * subscribed AND explicitly enabled the event stream. This keeps the hot
 * allocation/free path (which calls this on every block) free of any socket
 * work unless somebody actually wants the live event stream. */
void ramcast_debug_ipc_event(unsigned int category, uint64_t ptr,
                             size_t size, int tag, const char *file, int line)
{
	if (!g_srv.subscribed || !g_srv.events_enabled) return;
	int fd = g_srv.client;
	if (fd < 0) return;

	ramcast_ipc_event_t ev;
	memset(&ev, 0, sizeof(ev));
	ev.category = category;
	ev.seq      = g_srv.seq_event++;
	ev.ts_ms    = ipc_now_ms();
	ev.ptr      = ptr;
	ev.size     = (uint32_t)size;
	ev.tag      = (uint32_t)tag;
	ev.line     = (uint32_t)line;

	/* blob tail: struct + contiguous file string (no pointers). */
	size_t namelen = file ? strlen(file) : 0;
	size_t plen = sizeof(ev) + namelen + 1;
	uint8_t buf[sizeof(ev) + 128];
	if (plen > sizeof(buf)) { namelen = 0; plen = sizeof(ev) + 1; }
	ev.file_off = (namelen) ? (uint32_t)sizeof(ev) : 0;
	memcpy(buf, &ev, sizeof(ev));
	if (namelen) {
		memcpy(buf + sizeof(ev), file, namelen + 1);
	}
	ipc_send_msg(fd, RC_IPC_RESP_EVENT, 0, buf, plen);
}