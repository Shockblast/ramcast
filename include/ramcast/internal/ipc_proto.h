#ifndef RAMCAST_INTERNAL_IPC_PROTO_H
#define RAMCAST_INTERNAL_IPC_PROTO_H

/*
 * ipc_proto.h - Protocolo binario del monitor remoto (RAMView).
 *
 * Diseñado agnóstico de plataforma (misma definición sirve para un futuro
 * bridge de Dreamcast). El transporte v0 es socket Unix/TCP (Linux).
 *
 * Reglas:
 *   - Todos los campos en little-endian explícito (bajo LE en x86_64 amabas
 *     partes comparten orden; se valida con RC_IPC_BYTE_ORDER en el PING).
 *   - Enteros de tamaño fijo (uint16_t/uint32_t/uint64_t) para evitar que
 *     sizeof(struct) difiera entre máquinas. NO usar int/long/size_t crudos.
 *   - Versionado del protocolo: si cambia el layout, incrementar
 *     RC_IPC_PROTO_VERSION. El host y la app comparan en el handshake.
 *
 * Layout de un mensaje:
 *    [magic u32][ver u16][flags u16][len u32][type u8][seq u32][payload...]
 *
 * NOTA sobre endianness: no se usan sizeof(struct) en el socket; los strings
 * (file, name) viajan como bloques de bytes al final del payload (blob tail)
 * referenciados por offset u32 en cada struct. Esto mantiene el layout fijo.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RC_IPC_MAGIC           0x52434159    /* "RCAY" (RAMCast nano stream) */
#define RC_IPC_PROTO_VERSION   1
#define RC_IPC_HEADER_SIZE     17            /* 4+2+2+4+1+4 */

/* Payloads que contienen u64 deben ir empaquetados para que el layout en el
 * wire no dependa del padding del compilador (portable a bridges futuros). */
#define RC_IPC_PACKED __attribute__((packed))

/* Byte-order marker para validar endianness en el handshake PING. */
#define RC_IPC_BYTE_ORDER      0x01020304    /* en LE se lee como 0x04030201 */

/* ------------------------------------------------------------------ */
/* Tipos de mensaje. host -> app = request ; app -> host = response.   */
/* Rango 0..127 = request (host). Rango 128..255 = response/event (app).*/
/* ------------------------------------------------------------------ */
typedef enum {
	RC_IPC_REQ_PING       = 0,
	RC_IPC_REQ_SUBSCRIBE  = 1,
	RC_IPC_REQ_GET_METRICS= 2,
	RC_IPC_REQ_SNAPSHOT   = 3,
	RC_IPC_REQ_CHECK      = 4,
	RC_IPC_REQ_LEAK_REPORT= 5,
	RC_IPC_REQ_SET_DBG_LEVEL = 6,
	RC_IPC_REQ_QUIT       = 7,
	RC_IPC_REQ_GET_TREE   = 8,   /* Fase 2: árbol jerárquico de memoria */

	RC_IPC_RESP_PONG      = 128,
	RC_IPC_RESP_METRICS   = 129,
	RC_IPC_RESP_SNAPSHOT  = 130,
	RC_IPC_RESP_CHECK     = 131,
	RC_IPC_RESP_LEAK      = 132,
	RC_IPC_RESP_EVENT     = 133,
	RC_IPC_RESP_ERROR     = 134,
	RC_IPC_RESP_ACK       = 135,
	RC_IPC_RESP_TREE      = 136,  /* Fase 2: payload GET_TREE */
	RC_IPC_RESP_NODE_DIRTY= 137,  /* Fase 2: stream de ids de nodos sucios */
} ramcast_ipc_type_t;

/* Flags de mensaje (campo u16). */
enum {
	RC_IPC_FLAG_REQUEST = 0x0001,   /* bit de dirección: request host->app */
	RC_IPC_FLAG_MORE    = 0x0002    /* payload fragmentado (chunked) */
};

/* ------------------------------------------------------------------ */
/* Header de mensaje (conyugal a RC_IPC_HEADER_SIZE).                 */
/* ------------------------------------------------------------------ */
typedef struct ramcast_ipc_hdr_s {
	uint32_t magic;
	uint16_t ver;
	uint16_t flags;
	uint32_t len;          /* longitud del payload (no incluye el header) */
	uint8_t  type;
	uint32_t seq;          /* request id; el host correlaciona respuestas */
} ramcast_ipc_header_t;

static inline uint32_t rc_ipc_payload_len(const ramcast_ipc_header_t *h)
{
	return h->len;
}

/* ------------------------------------------------------------------ */
/* Payloads - request (host -> app)                                   */
/* ------------------------------------------------------------------ */

/* RC_IPC_REQ_PING: sin payload. */
/* RC_IPC_REQ_GET_METRICS: sin payload. */
/* RC_IPC_REQ_SNAPSHOT: sin payload (devuelve RESP_SNAPSHOT). */
/* RC_IPC_REQ_CHECK: sin payload. */
/* RC_IPC_REQ_LEAK_REPORT: sin payload. */
/* RC_IPC_REQ_QUIT: sin payload. */

typedef struct ramcast_ipc_subscribe_s {
	uint32_t interval_ms;  /* 0 = solo eventos push; >0 = + metrics periodicas */
	uint32_t flags;        /* reservado */
} ramcast_ipc_subscribe_t;

typedef struct ramcast_ipc_set_dbglevel_s {
	uint32_t dbg_flags;    /* bitmask RAMCAST_DBG_* */
	int32_t  log_level;    /* RC_DBG_NONE..RC_DBG_TRACE */
} ramcast_ipc_set_dbglevel_t;

/* ------------------------------------------------------------------ */
/* Payloads - response/event (app -> host)                            */
/* ------------------------------------------------------------------ */

typedef struct ramcast_ipc_pong_s {
	uint32_t byte_order;       /* RC_IPC_BYTE_ORDER (validar endianness) */
	uint32_t proto_version;    /* RC_IPC_PROTO_VERSION */
	uint32_t ramcast_major;    /* version de la libreria */
	uint32_t ramcast_minor;
	uint32_t ramcast_patch;
	uint32_t dbg_flags;        /* ramcast_dbg_flags actual */
	uint32_t flags;            /* reservado */
} ramcast_ipc_pong_t;

/* Metricas de un muestreo (RC_IPC_RESP_METRICS). Todos los campos son
 * agregados calculados por el debug; no punteros (evita leak de direcciones). */
typedef struct ramcast_ipc_metrics_s {
	uint32_t seq_metrics;      /* contador para detectar muestras perdidas */
	uint32_t island_count;
	uint32_t live_allocs;      /* allocs no liberadas (tracker) */
	uint32_t free_allocs;      /* total de allocs liberadas */
	uint32_t leaked_allocs;    /* allocs marcadas como leak */
	uint64_t bytes_total;      /* pool total en bytes */
	uint64_t bytes_used;       /* bytes en uso (managed + islands) */
	uint64_t bytes_free;       /* bytes libres */
	uint64_t fragment_bins[8]; /* histograma de tamaño de bloques libres */
	uint32_t max_frag_size;    /* mayor bloque libre contiguo */
	uint32_t canary_corrupt;   /* nº de canaries corruptos detectados */
	uint32_t event_count;      /* nº de eventos desde el inicio */
	uint32_t reserved[4];
} RC_IPC_PACKED ramcast_ipc_metrics_t;

/* Resultado de integridad (RC_IPC_RESP_CHECK). */
typedef struct ramcast_ipc_check_s {
	uint32_t status;           /* 0=OK, 1=corrupción detectada */
	uint32_t checks_done;      /* nº de comprobaciones ejecutadas */
	uint32_t corrupt_blocks;   /* nº de bloques corruptos */
	uint32_t corrupt_islands;  /* nº de islas corruptas */
	uint32_t canary_errors;    /* nº de canaries corruptos */
	uint32_t reserved[4];
} ramcast_ipc_check_t;

/* Una entrada de leak (RC_IPC_RESP_LEAK: array contiguo de estas structs).
 * name/file strings en after del payload, apuntados por offset u32. */
typedef struct ramcast_ipc_leak_s {
	uint32_t size;
	uint32_t tag;
	uint32_t file_off;         /* offset del string file en el payload */
	uint32_t line;
	uint64_t ptr;              /* dirección nominal (solo diagnóstico) */
	uint32_t reserved[2];
} RC_IPC_PACKED ramcast_ipc_leak_t;

/* Evento tipado (RC_IPC_RESP_EVENT). category = RC_IPC_EV_*. */
enum {
	RC_IPC_EV_ALLOC  = 0,
	RC_IPC_EV_FREE   = 1,
	RC_IPC_EV_LEAK   = 2,
	RC_IPC_EV_CANARY = 3,
	RC_IPC_EV_GUARD  = 4,
	RC_IPC_EV_PANIC  = 5,
	RC_IPC_EV_INFO   = 6
};

typedef struct ramcast_ipc_event_s {
	uint32_t category;
	uint32_t seq;            /* eventos consecutivos para detectar pérdida */
	uint64_t ts_ms;          /* timestamp monotonic (ms) */
	uint64_t ptr;
	uint32_t size;
	uint32_t tag;
	uint32_t file_off;       /* offset de string file en el payload */
	uint32_t line;
	uint32_t reserved[2];
} RC_IPC_PACKED ramcast_ipc_event_t;

typedef struct ramcast_ipc_error_s {
	uint32_t code;           /* codigo de error */
	uint32_t errno_req;      /* errno en el request que fallo */
	char     msg[64];
} ramcast_ipc_error_t;

/* ------------------------------------------------------------------ */
/* Constantes de error                                               */
/* ------------------------------------------------------------------ */
#define RC_IPC_ERR_NONE      0
#define RC_IPC_ERR_BAD_MAGIC 1
#define RC_IPC_ERR_BAD_VER   2
#define RC_IPC_ERR_BAD_LEN   3
#define RC_IPC_ERR_UNKNOWN   4
#define RC_IPC_ERR_UNSUPPORTED 5
#define RC_IPC_ERR_TOO_BIG   6

/* Límites del RESP_LEAK (acordados protocolo; ver ipc_send_leak_report). */
#define RC_IPC_LEAK_MAX      192u
#define RC_IPC_LEAK_STRPOOL  4096u

/* ------------------------------------------------------------------ */
/* Fase 2 — Árbol de memoria (GET_TREE / RESP_TREE)                    */
/* ------------------------------------------------------------------ */
/* Tipos de nodo del árbol jerárquico. */
enum {
	RC_IPC_NODE_ISLAND   = 0,
	RC_IPC_NODE_BUFFER   = 1,
	RC_IPC_NODE_REGION   = 2,
	RC_IPC_NODE_UNNAMED  = 3   /* (resto sin nombre) de un padre, por contención */
};

/* Límites para serializar el árbol (acordados protocolo). */
#define RC_IPC_TREE_MAXNODES  512u
#define RC_IPC_TREE_STRPOOL  16384u

/* Un nodo del árbol. String `name` en blob tail apuntado por name_off (0=sín). */
typedef struct RC_IPC_PACKED ramcast_ipc_node_s {
	uint32_t id;          /* id asignado en este muestreo (0..n) */
	uint32_t parent_id;   /* 0xFFFFFFFF = raíz */
	uint32_t kind;        /* RC_IPC_NODE_* */
	uint64_t used, cap, free;   /* bytes por nodo */
	uint64_t addr_lo, addr_hi;  /* rango de memoria (contención) */
	uint32_t tag;
	uint32_t name_off;    /* offset del string name en el blob tail */
	uint32_t reserved[4];
} ramcast_ipc_node_t;

/* Payload de RESP_NODE_DIRTY: [count u32][id x count ...] ids cambiados. */

#ifdef __cplusplus
}
#endif

#endif /* RAMCAST_INTERNAL_IPC_PROTO_H */