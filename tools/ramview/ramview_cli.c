/*
 * ramview_cli.c - Cliente de consola del monitor remoto RAMView.
 *
 * Se conecta al servidor IPC de una app instrumentada con el debug companion
 * y muestra su estado: handshake, métricas e integridad.
 *
 * Uso: ramview_cli [socket_path] [--check] [--leak] [--tree]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "ramview_client.h"

/* Imprime el árbol jerárquico de memoria (RESP_TREE). */
static void cli_print_tree(const uint8_t *lbuf, long ln, int show_zero)
{
	size_t str_off = RC_IPC_TREE_MAXNODES * sizeof(ramcast_ipc_node_t);
	if (ln <= 0)
		return;
	unsigned n = (unsigned)((long)str_off < ln
		? RC_IPC_TREE_MAXNODES : ln / (long)sizeof(ramcast_ipc_node_t));
	printf("\n== Memory tree ==\n");
	for (unsigned i = 0; i < n; i++) {
		ramcast_ipc_node_t *nd =
			(ramcast_ipc_node_t *)(lbuf + i * sizeof(*nd));
		if (nd->id >= RC_IPC_TREE_MAXNODES)
			break;
		const char *name = (nd->name_off && nd->name_off < (uint32_t)ln)
				   ? (const char *)(lbuf + nd->name_off) : "(?)";
		if (!show_zero && nd->used == 0 && nd->cap == 0)
			continue;
		const char *kind =
			nd->kind == RC_IPC_NODE_ISLAND ? "isl" :
			nd->kind == RC_IPC_NODE_BUFFER ? "buf" :
			nd->kind == RC_IPC_NODE_REGION ? "reg" : "res";
		printf("  %s %-28s used=%6llu cap=%6llu free=%6llu\n",
		       kind, name, (unsigned long long)nd->used,
		       (unsigned long long)nd->cap, (unsigned long long)nd->free);
	}
}

int main(int argc, char **argv)
{
	const char *sock = "/tmp/ramcast_test.sock";
	int do_check = 0, do_leak = 0, do_tree = 0, show_zero = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--check")) do_check = 1;
		else if (!strcmp(argv[i], "--leak")) do_leak = 1;
		else if (!strcmp(argv[i], "--tree")) do_tree = 1;
		else if (!strcmp(argv[i], "--show-zero")) show_zero = 1;
		else sock = argv[i];
	}

	int fd = rv_connect(sock);
	if (fd < 0) { fprintf(stderr, "cannot connect to %s\n", sock); return 1; }

	uint8_t buf[4096];

	/* PING -> PONG */
	rv_send(fd, RC_IPC_REQ_PING, NULL, 0);
	int n = rv_recv_type(fd, RC_IPC_RESP_PONG, buf, sizeof(buf));
	if (n < 0) { fprintf(stderr, "handshake failed\n"); return 1; }
	ramcast_ipc_pong_t pong;
	memcpy(&pong, buf, sizeof(pong));
	printf("== RAMView connected (%s) ==\n", sock);
	printf("  protocol version : %u\n", pong.proto_version);
	printf("  byte order       : %s\n",
	       (pong.byte_order == RC_IPC_BYTE_ORDER) ? "little-endian (ok)" : "MISMATCH");
	printf("  debug flags      : 0x%x\n", pong.dbg_flags);

	/* GET_METRICS -> METRICS */
	rv_send(fd, RC_IPC_REQ_GET_METRICS, NULL, 0);
	n = rv_recv_type(fd, RC_IPC_RESP_METRICS, buf, sizeof(buf));
	if (n >= 0) {
		ramcast_ipc_metrics_t m;
		memcpy(&m, buf, sizeof(m));
		printf("\n== Metrics ==\n");
		printf("  islands      : %u\n", m.island_count);
		printf("  live allocs  : %u\n", m.live_allocs);
		printf("  pool total   : %llu bytes\n", (unsigned long long)m.bytes_total);
		printf("  pool used    : %llu bytes\n", (unsigned long long)m.bytes_used);
		printf("  pool free    : %llu bytes\n", (unsigned long long)m.bytes_free);
		printf("  max free blk : %u bytes\n", m.max_frag_size);
	}

	if (do_check) {
		rv_send(fd, RC_IPC_REQ_CHECK, NULL, 0);
		n = rv_recv_type(fd, RC_IPC_RESP_CHECK, buf, sizeof(buf));
		if (n >= 0) {
			ramcast_ipc_check_t c;
			memcpy(&c, buf, sizeof(c));
			printf("\n== Check ==\n  status: %s (checks=%u)\n",
			       c.status ? "CORRUPTION" : "OK", c.checks_done);
		}
	}

	if (do_leak) {
		rv_send(fd, RC_IPC_REQ_LEAK_REPORT, NULL, 0);
		/* La respuesta puede llegar fragmentada como un único mensaje. */
		uint8_t lbuf[RC_IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t)
		             + RC_IPC_LEAK_STRPOOL];
		int ln = rv_recv_type(fd, RC_IPC_RESP_LEAK, lbuf, sizeof(lbuf));
		if (ln >= 0) {
			printf("\n== Leaks ==\n");
			if (ln > 0) {
				size_t str_off = RC_IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t);
				unsigned n = (unsigned)(ln > (long)str_off
					? RC_IPC_LEAK_MAX : ln / sizeof(ramcast_ipc_leak_t));
				for (unsigned i = 0; i < n; i++) {
					ramcast_ipc_leak_t *L =
						(ramcast_ipc_leak_t *)(lbuf + i * sizeof(*L));
					const char *file = (L->file_off && L->file_off < (uint32_t)ln)
						? (const char *)(lbuf + L->file_off) : "?";
					printf("  %-24s:%u  size=%u tag=%d\n",
					       file, L->line, L->size, L->tag);
				}
			} else {
				printf("  (no leaks)\n");
			}
		}
	}

	if (do_tree) {
		rv_send(fd, RC_IPC_REQ_GET_TREE, NULL, 0);
		uint8_t tbuf[RC_IPC_TREE_MAXNODES * sizeof(ramcast_ipc_node_t)
		             + RC_IPC_TREE_STRPOOL];
		int tn = rv_recv_type(fd, RC_IPC_RESP_TREE, tbuf, sizeof(tbuf));
		if (tn < 0) {
			fprintf(stderr, "tree request failed\n");
			return 1;
		}
		cli_print_tree(tbuf, tn, show_zero);
	}

	close(fd);
	return 0;
}