/*
 * ipc.c - Servidor IPC del debug companion para el monitor remoto (RAMView).
 *
 * Sirve métricas/eventos y responde comandos de control (CHECK, LEAK_REPORT,
 * SNAPSHOT, SET_DBG_LEVEL) a una herramienta externa. v0: Linux (af_unix/TCP).
 *
 * Concurrencia:
 *   - Modo thread   : se lanza un hilo dedicado al aceptar un cliente.
 *   - Modo poll     : `Mem_DebugServerPoll()` se llama desde el main loop de la
 *                     app (evita hilos por completo).
 * Se mantiene una mutex propia para no tocar los locks internos de ramcast;
 * las llamadas a API pública del debug (Mem_Check, etc.) se realizan bajo la
 * mutex del debug ya existente (recursivo) y NO bajo esta mutex IPC.
 *
 * Throttling / dedupe: `ramcast_debug_ipc_notify()` marca métricas como sucias.
 * Solo se emiten METRICS cuando hay cambios y como mucho a 20 Hz.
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

#include <ramcast/ramcast.h>
#include <ramcast/internal/ipc_proto.h>
#include <ramcast/internal/types.h>
#include "debug_internal.h"

/* Máxima frecuencia de envío de métricas (ms) = 20 Hz. */
#define IPC_METRICS_MIN_INTERVAL_MS 50u
/* Máxima frecuencia de envío del árbol (ms) = 2 Hz (más grande que métricas). */
#define IPC_TREE_MIN_INTERVAL_MS 500u
/* Tamaño de buffer de lectura/write de mensajes. */
#define IPC_IO_BUFSZ 4096u
/* Máximo de entradas de pery struct en una respuesta de leaks. */
#define IPC_LEAK_MAX      RC_IPC_LEAK_MAX
/* Máximo acumulado de strings de archivo en la respuesta de leaks. */
#define IPC_LEAK_STRPOOL  RC_IPC_LEAK_STRPOOL

/* Mutex global recursiva que protege el alloc/free (platform/linux/lock.h).
 * Se toma para construir el árbol con una instantánea consistente de las
 * listas de islands/buffers/regiones mientras la app aloja en otro hilo. */
extern pthread_mutex_t managed_mutex;

typedef struct {
	int         listener;       /* fd del listener (af_unix o TCP) */
	int         client;         /* fd del cliente actual, o -1 */
	char        is_tcp;         /* 1 = TCP, 0 = af_unix */
	pthread_t   thread;         /* hilo de aceptación */
	int         thread_running;
int        poll_mode;      /* 1 = el usuario llama Mem_DebugServerPoll */
	unsigned   subscribed;     /* el cliente pidió SUBSCRIBE */
	pthread_mutex_t lock;

	/* Throttle */
	uint32_t    dirty;          /* contador de "hay cambios que reportar" */
	uint32_t    tree_dirty;     /* el árbol cambió (stream NODE_DIRTY/tree) */
	uint64_t    last_metrics_ms;
	uint64_t    last_tree_ms;
	uint32_t    seq_msg;        /* seq de mensajes salientes */
	uint32_t    seq_event;      /* seq de eventos */
} ramcast_ipc_srv_t;

static ramcast_ipc_srv_t g_srv = { .listener = -1, .client = -1 };

static uint64_t ipc_now_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000u + (uint64_t)(tv.tv_usec / 1000u);
}

/* ------------------------------------------------------------------ */
/* Framing: escribe el header; payload ya en `buf` (blob LE).          */
/* ------------------------------------------------------------------ */
static int ipc_send_msg(int fd, uint8_t type, uint16_t flags,
                        const void *payload, size_t plen)
{
	uint8_t hdr[RC_IPC_HEADER_SIZE];
	uint32_t host_magic = RC_IPC_MAGIC; /* LE bajo x86_64; valida PONG */

	memcpy(hdr + 0,  &host_magic,      4);
	{ uint16_t ver = RC_IPC_PROTO_VERSION; memcpy(hdr + 4, &ver, 2); }
	{ uint16_t f   = 0;                    memcpy(hdr + 6, &f,  2); }
	{ uint32_t l   = (uint32_t)plen;       memcpy(hdr + 8, &l,  4); }
	{ uint8_t  t   = type;                 memcpy(hdr + 12, &t, 1); }
	{ uint32_t s   = g_srv.seq_msg++;      memcpy(hdr + 13, &s, 4); }

	/* MSG_NOSIGNAL: nunca acarrear SIGPIPE por escribir a un cliente muerto,
	   sin importar la disposición de la señal del proceso. El write() falla
	   (EPIPE) y el caller decide; no mata el juego. */
	if (send(fd, hdr, RC_IPC_HEADER_SIZE, MSG_NOSIGNAL) != RC_IPC_HEADER_SIZE)
		return -1;
	if (plen && send(fd, payload, plen, MSG_NOSIGNAL) != (ssize_t)plen)
		return -1;
	return 0;
}

/* Lee un header completo. Retorna:
 *   1 = header completo leído (llenar *h)
 *   0 = no hay datos aún (EAGAIN) en fd no-bloqueante
 *  -1 = EOF o error (cliente desconectado)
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
				return (got > 0) ? -1 : 0;   /* parcial sin final = corrupto */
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

/* Evita que -O2 inline y analice (mal) el rango de len llegando a read(). */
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
/* Recolección de métricas agregadas desde el estado global.           */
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
	/* managed heap: recorrer la free-list para histograma de bloques libres */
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

/* Serializa las fugas del tracker como respuesta tipada RC_IPC_RESP_LEAK.
 * Layout: [leak *n][blob de strings de file]. Cada .file_off apunta dentro
 * del blob (offset relativo al inicio del payload). */
static int ipc_send_leak_report(int fd)
{
	if (!debug_tracker || debug_tracker->entry_count <= 0) {
		ipc_send_msg(fd, RC_IPC_RESP_LEAK, 0, NULL, 0);
		return 0;
	}

	static uint8_t buf[IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t)
	                   + IPC_LEAK_STRPOOL];
	const size_t str_off = IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t);
	size_t sptr = str_off;      /* cursor de escritura del blob */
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

	/* Cero el resto de cabeceras por si el cliente espera un array fijo. */
	if (n < IPC_LEAK_MAX) {
		memset(buf + n * sizeof(ramcast_ipc_leak_t), 0,
		       (IPC_LEAK_MAX - n) * sizeof(ramcast_ipc_leak_t));
	}
	return ipc_send_msg(fd, RC_IPC_RESP_LEAK, 0, buf,
	                    (size_t)n * sizeof(ramcast_ipc_leak_t) + (sptr - str_off));
}

/* ------------------------------------------------------------------ */
/* Fase 2 — Árbol jerárquico (GET_TREE).                               */
/* ------------------------------------------------------------------ */
/* Contención de rango: una región pertenece al contenedor más pequeño
 * (buffer si cabe en su rango, si no el island). El resto sin nombrar
 * (used del padre - suma de hijos nombrados) se reporta como UNNAMED.
 * Conservación garantizada: used(island) = Σbuffer + Σregion + resto. */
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

/* ----- Contención de rangos (Fase 2, con anidación región->región) ---- */
typedef struct {
	int kind;               /* ISLAND | BUFFER | REGION */
	void *ptr;              /* island / ramcast_buffer_t / region */
	uintptr_t lo, hi;       /* rango [lo, hi) del contenedor */
} ipc_container_t;

static int ipc_range_contains(uintptr_t clo, uintptr_t chi,
			      const struct ramcast_region_s *r)
{
	uintptr_t rlo = (uintptr_t)r->base;
	uintptr_t rhi = rlo + r->size;
	return clo <= rlo && chi >= rhi;
}

/* Menor contenedor que contiene por completo la región `r` dentro de `isl`.
 * Busca entre buffers y regiones (excluyendo r). Si no hay, ISLAND. */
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

/* Suma used de las regiones de `isl` cuyo contenedor directo es `par`. */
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

/* Nodo para declarar la región `r` como contenedor de sus hijos. */
static ipc_container_t ipc_container_of_region(const struct ramcast_region_s *r)
{
	ipc_container_t c = { RC_IPC_NODE_REGION, (void *)r,
		(uintptr_t)r->base, (uintptr_t)r->base + r->size };
	return c;
}

/* Declaración previa (definida más abajo). */
static int ipc_tree_add_node(ramcast_ipc_node_t *nodes, const char **names,
			     size_t max, size_t *n, uint32_t id, uint32_t parent,
			     uint32_t kind, uint64_t used, uint64_t cap,
			     uint64_t free, uint64_t lo, uint64_t hi,
			     uint32_t tag, const char *name);

/* Emite recursivamente todas las regiones cuya contención directa es `par`. */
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

/* Escribe un nodo; devuelve su id o -1 si no queda espacio. */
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

	pthread_mutex_lock(&managed_mutex);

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

		/* Buffers del island + sus regiones (y sub-regiones) + resto. */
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
			/* Regiones directas del buffer + sub-regiones recursivas. */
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

		/* Regiones directas del island (+ sub-regiones recursivas). */
		ipc_tree_emit_regions(isl, &isl_par, isl_id, nodes, names,
				      RC_IPC_TREE_MAXNODES, &n, &id);

		/* Resto sin nombre del island. */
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

	/* Serialización en dos fases: nodos y luego blob de strings. */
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
	/* Re-copiar nodos (name_off acabados de rellenar). */
	memcpy(buf, nodes, n * sizeof(ramcast_ipc_node_t));

	int rv = ipc_send_msg(fd, RC_IPC_RESP_TREE, 0, buf, sptr);
	pthread_mutex_unlock(&managed_mutex);
	free(buf);
	return rv;
}

/* ------------------------------------------------------------------ */
/* Manejo de comandos del host.                                         */
/* ------------------------------------------------------------------ */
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
		Mem_DebugCheck();
		{ ramcast_ipc_check_t c;
		  memset(&c, 0, sizeof(c));
		  c.status = 0; c.checks_done = 1;
		  ipc_send_msg(fd, RC_IPC_RESP_CHECK, 0, &c, sizeof(c)); }
		break;
	case RC_IPC_REQ_LEAK_REPORT:
		/* Responde con datos tipados; el dump textual sigue en la app. */
		Mem_DebugLeakReport();
		ipc_send_leak_report(fd);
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
		/* v0: enviamos ACK; el dump binario completo es trabajo de snapshot. */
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

/* Procesa los mensajes disponibles de un cliente (fd no-bloqueante).
 * Retorna 1 mientras el cliente siga conectado, 0 cuando se desconecta. */
static int ipc_service_client(int fd)
{
	for (;;) {
		ramcast_ipc_header_t h;
		uint8_t payload[IPC_IO_BUFSZ];
		int r = ipc_recv_hdr(fd, &h);
		if (r == 0) return 1;               /* sin más datos por ahora */
		if (r < 0) return 0;                /* desconectado */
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
/* Empuje de métricas (throttle 20 Hz) y del árbol (throttle 2 Hz).
 * Emitidos cuando están sucios. El stream del árbol envía primero un
 * RESP_NODE_DIRTY (señal "cambió") y luego el RESP_TREE completo. */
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
			uint32_t changed = 1;   /* señal de cambio; ids son por-muestra */
			ipc_send_msg(fd, RC_IPC_RESP_NODE_DIRTY, 0, &changed,
			             sizeof(changed));
			ipc_send_tree(fd);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Hilo / poll                                                         */
/* ------------------------------------------------------------------ */
static void *ipc_thread_main(void *arg)
{
	(void)arg;
	while (g_srv.thread_running) {
		if (g_srv.client < 0) {
			g_srv.client = accept(g_srv.listener, NULL, NULL);
			if (g_srv.client >= 0) {
				int fl = fcntl(g_srv.client, F_GETFL, 0);
				fcntl(g_srv.client, F_SETFL, fl | O_NONBLOCK);
				g_srv.subscribed = 0;
			}
			continue;
		}
		ipc_push_if_dirty(g_srv.client, 0);
		if (ipc_service_client(g_srv.client) == 0) {
			close(g_srv.client);
			g_srv.client = -1;
		}
		usleep(1000); /* 1 ms de tiempo de espera */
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
/* API pública (strong overrides de los stubs débiles)                  */
/* ------------------------------------------------------------------ */
int Mem_DebugServerStartUnix(const char *socket_path)
{
	if (!socket_path) return -1;
	signal(SIGPIPE, SIG_IGN);   /* write() a cliente muerto no debe matar el proceso */
	pthread_mutex_lock(&g_srv.lock);
	if (g_srv.listener >= 0) { pthread_mutex_unlock(&g_srv.lock); return 0; }
	int fd = ipc_open_unix(socket_path);
	if (fd < 0) { pthread_mutex_unlock(&g_srv.lock); return -1; }
	g_srv.listener = fd;
	g_srv.is_tcp   = 0;
	g_srv.client   = -1;
	g_srv.poll_mode = 0;
	g_srv.thread_running = 1;
	pthread_create(&g_srv.thread, NULL, ipc_thread_main, NULL);
	pthread_mutex_unlock(&g_srv.lock);
	return 0;
}

int Mem_DebugServerStartTcp(uint16_t port)
{
	signal(SIGPIPE, SIG_IGN);   /* write() a cliente muerto no debe matar el proceso */
	pthread_mutex_lock(&g_srv.lock);
	if (g_srv.listener >= 0) { pthread_mutex_unlock(&g_srv.lock); return 0; }
	int fd = ipc_open_tcp(port);
	if (fd < 0) { pthread_mutex_unlock(&g_srv.lock); return -1; }
	g_srv.listener = fd;
	g_srv.is_tcp   = 1;
	g_srv.client   = -1;
	g_srv.poll_mode = 0;
	g_srv.thread_running = 1;
	pthread_create(&g_srv.thread, NULL, ipc_thread_main, NULL);
	pthread_mutex_unlock(&g_srv.lock);
	return 0;
}

void Mem_DebugServerStop(void)
{
	pthread_mutex_lock(&g_srv.lock);
	g_srv.thread_running = 0;
	if (g_srv.client >= 0) { close(g_srv.client); g_srv.client = -1; }
	if (g_srv.listener >= 0) { close(g_srv.listener); g_srv.listener = -1; }
	pthread_mutex_unlock(&g_srv.lock);
}

void Mem_DebugServerPoll(void)
{
	if (!g_srv.poll_mode && g_srv.thread_running && g_srv.listener >= 0) {
		/* El hilo ya atiende; poll no-op. */
		return;
	}
	if (g_srv.client < 0 && g_srv.listener >= 0) {
		g_srv.client = accept(g_srv.listener, NULL, NULL);
		if (g_srv.client >= 0) {
			int fl = fcntl(g_srv.client, F_GETFL, 0);
			fcntl(g_srv.client, F_SETFL, fl | O_NONBLOCK);
		}
	}
	if (g_srv.client >= 0) {
		ipc_push_if_dirty(g_srv.client, 1);
		if (ipc_service_client(g_srv.client) == 0) {
			close(g_srv.client);
			g_srv.client = -1;
		}
	}
}

/* Notifica un cambio genérico (marcar métricas y árbol sucios). */
void ramcast_debug_ipc_notify(unsigned int category)
{
	(void)category;
	g_srv.dirty = 1;
	g_srv.tree_dirty = 1;
}

/* Empuja un evento tipado al stream (dedupe de eventos: no saturar). */
void ramcast_debug_ipc_event(unsigned int category, uint64_t ptr,
                             size_t size, int tag, const char *file, int line)
{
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

	/* blob tail: struct + string file contiguos (sin punteros). */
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