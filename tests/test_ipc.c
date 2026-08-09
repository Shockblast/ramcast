/*
 * test_ipc.c - Test de integración del servidor IPC del debug companion.
 *
 * Valida el protocolo end-to-end sin necesidad de procesos externos: arranca
 * el servidor af_unix en el mismo proceso, se conecta como cliente y verifica
 * PING->PONG, GET_METRICS->METRICS, CHECK->RESP_CHECK y SET_DBG_LEVEL->ACK.
 *
 * Exit 0 = pass. Cualquier assert/exit distinto = fail.
 */

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <ramcast/ramcast.h>
#include <ramcast/ramcast_debug.h>
#include <ramcast/internal/ipc_proto.h>

#define TEST_SOCK "/tmp/ramcast_ipc_test.sock"

static int connect_client(void)
{
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	assert(fd >= 0);
	struct sockaddr_un a;
	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	strncpy(a.sun_path, TEST_SOCK, sizeof(a.sun_path) - 1);
	int r = connect(fd, (struct sockaddr *)&a, sizeof(a));
	assert(r == 0);
	return fd;
}

static void send_request(int fd, uint8_t type, const void *payload, size_t plen)
{
	uint8_t hdr[RC_IPC_HEADER_SIZE];
	uint32_t magic = RC_IPC_MAGIC;
	uint16_t ver = RC_IPC_PROTO_VERSION;
	uint16_t flags = RC_IPC_FLAG_REQUEST;
	uint32_t len = (uint32_t)plen;
	uint32_t seq = 1;
	memcpy(hdr + 0, &magic, 4);
	memcpy(hdr + 4, &ver, 2);
	memcpy(hdr + 6, &flags, 2);
	memcpy(hdr + 8, &len, 4);
	memcpy(hdr + 12, &type, 1);
	memcpy(hdr + 13, &seq, 4);
	assert(write(fd, hdr, RC_IPC_HEADER_SIZE) == RC_IPC_HEADER_SIZE);
	if (plen) assert(write(fd, payload, plen) == (ssize_t)plen);
}

/* Lee un mensaje; itera hasta que aparezca el tipo deseado. */
static int recv_message(int fd, uint8_t *type, void *payload, size_t max)
{
	for (int tries = 0; tries < 200; tries++) {
		uint8_t hdr[RC_IPC_HEADER_SIZE];
		size_t got = 0;
		while (got < sizeof(hdr)) {
			ssize_t r = read(fd, hdr + got, sizeof(hdr) - got);
			if (r <= 0) return -1;
			got += (size_t)r;
		}
		uint32_t magic, len, seq;
		uint16_t ver, flags;
		uint8_t t;
		memcpy(&magic, hdr + 0, 4);
		memcpy(&ver, hdr + 4, 2);
		memcpy(&flags, hdr + 6, 2);
		memcpy(&len, hdr + 8, 4);
		memcpy(&t, hdr + 12, 1);
		memcpy(&seq, hdr + 13, 4);
		assert(magic == RC_IPC_MAGIC);
		assert(ver == RC_IPC_PROTO_VERSION);
		if (len > max) return -1;
		size_t pg = 0;
		while (pg < len) {
			ssize_t r = read(fd, (uint8_t *)payload + pg, len - pg);
			if (r <= 0) return -1;
			pg += (size_t)r;
		}
		*type = t;
		return (int)len;
	}
	return -1;
}

int main(void)
{
	Mem_Init(NULL);

	assert(Mem_DebugServerStartUnix(TEST_SOCK) == 0);

	/* Generar carga: una fuga intencional (buffer de island, no liberado)
	 * que el tracker sí registra de forma fiable sin tocar el managed heap. */
	ramcast_island_t isl = Mem_CreateIsland("test", RAMCAST_KB(16),
	                                        RC_TAG_SYSTEM, RAMCAST_ISL_TRANSIENT);
	assert(isl != NULL);
	ramcast_buffer_t leak = Mem_BufferCreate(isl, "leakbuf", 4096, RC_TAG_SYSTEM);
	assert(leak != NULL);

	int fd = connect_client();

	/* PING -> PONG */
	send_request(fd, RC_IPC_REQ_PING, NULL, 0);
	uint8_t type;
	uint8_t buf[512];
	int n = recv_message(fd, &type, buf, sizeof(buf));
	assert(n == sizeof(ramcast_ipc_pong_t));
	assert(type == RC_IPC_RESP_PONG);
	ramcast_ipc_pong_t pong;
	memcpy(&pong, buf, sizeof(pong));
	assert(pong.byte_order == RC_IPC_BYTE_ORDER);
	assert(pong.proto_version == RC_IPC_PROTO_VERSION);
	assert(pong.dbg_flags == (RAMCAST_DBG_CANARY | RAMCAST_DBG_FILL |
	                          RAMCAST_DBG_TRACK | RAMCAST_DBG_LOGGING));

	/* GET_METRICS -> METRICS */
	send_request(fd, RC_IPC_REQ_GET_METRICS, NULL, 0);
	n = recv_message(fd, &type, buf, sizeof(buf));
	assert(type == RC_IPC_RESP_METRICS);
	ramcast_ipc_metrics_t met;
	memcpy(&met, buf, sizeof(met));
	assert(met.island_count >= 1);

	/* CHECK -> RESP_CHECK */
	send_request(fd, RC_IPC_REQ_CHECK, NULL, 0);
	n = recv_message(fd, &type, buf, sizeof(buf));
	assert(type == RC_IPC_RESP_CHECK);

	/* SET_DBG_LEVEL -> ACK */
	ramcast_ipc_set_dbglevel_t lvl;
	lvl.dbg_flags = RAMCAST_DBG_TRACK | RAMCAST_DBG_CANARY;
	lvl.log_level = RC_DBG_INFO;
	send_request(fd, RC_IPC_REQ_SET_DBG_LEVEL, &lvl, sizeof(lvl));
	n = recv_message(fd, &type, buf, sizeof(buf));
	assert(type == RC_IPC_RESP_ACK);

	/* LEAK_REPORT -> RESP_LEAK (1 fuga intencional creada arriba) */
	send_request(fd, RC_IPC_REQ_LEAK_REPORT, NULL, 0);
	{
		uint8_t lbr[RC_IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t)
		            + RC_IPC_LEAK_STRPOOL];
		n = recv_message(fd, &type, lbr, sizeof(lbr));
		assert(type == RC_IPC_RESP_LEAK);
		assert(n >= (int)sizeof(ramcast_ipc_leak_t)); /* al menos 1 leak */
	}

	Mem_DebugServerStop();
	unlink(TEST_SOCK);

	printf("PASS: test_ipc\n");
	return 0;
}