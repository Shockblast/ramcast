#ifndef RAMVIEW_CLIENT_H
#define RAMVIEW_CLIENT_H
/*
 * ramview_client.h - Cliente del protocolo IPC de RAMView (compartido por el
 * CLI y la GUI). Conecta a una app instrumentada con el debug companion.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "ramcast/internal/ipc_proto.h"

/* --- Conexión --- */
static inline int rv_connect(const char *path)
{
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	struct sockaddr_un a;
	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	strncpy(a.sun_path, path, sizeof(a.sun_path) - 1);
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

/* --- Envío de request --- */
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
	if (write(fd, hdr, RC_IPC_HEADER_SIZE) != RC_IPC_HEADER_SIZE) return -1;
	if (plen && write(fd, payload, plen) != (ssize_t)plen) return -1;
	return 0;
}

/* --- Recepción: lee hasta obtener el `want` deseado. Retorna len o -1. --- */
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

#endif /* RAMVIEW_CLIENT_H */