#ifndef RAMCAST_INTERNAL_BUFFER_H
#define RAMCAST_INTERNAL_BUFFER_H

#include <stddef.h>
#include <stdint.h>
#include "cache.h"

#define RAMCAST_BUFFER_NAME_LEN 32
#define RAMCAST_BUFFER_MAGIC    0x42554652   /* "BUFR" */

struct ramcast_island_s;

typedef enum {
	RAMCAST_BUF_STATIC,   /* island-backed, bump-allocated, fixed-size */
	RAMCAST_BUF_DYNAMIC   /* managed-heap-backed, resizable */
} ramcast_buf_type_t;

typedef struct ramcast_buffer_s *ramcast_buffer_t;

struct ramcast_buffer_s {
	char                 name[RAMCAST_BUFFER_NAME_LEN];
	uint8_t             *data;
	size_t               size;
	size_t               capacity;
	size_t               max_size;
	int                  tag;
	struct ramcast_buffer_s *next;
	uint32_t             epoch;
	ramcast_buf_type_t   type;
	struct ramcast_island_s *island;
	uint32_t             magic;
} RAMCAST_ALIGNAS_SIZE(32);

#endif /* RAMCAST_INTERNAL_BUFFER_H */
