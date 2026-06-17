#ifndef RAMCAST_DREAMCAST_FILE_H
#define RAMCAST_DREAMCAST_FILE_H

#include <kos/fs.h>

#define RAMCAST_FILE_OPEN(path, mode)    ((void *)(intptr_t)fs_open(path, O_RDONLY))
#define RAMCAST_FILE_READ(buf, size, fp) fs_read((file_t)(intptr_t)(fp), buf, size)
#define RAMCAST_FILE_CLOSE(fp)           fs_close((file_t)(intptr_t)(fp))
#define RAMCAST_FILE_VALID(fp)           ((int)(intptr_t)(fp) >= 0)
#define RAMCAST_FILE_TOTAL(fp)           fs_total((file_t)(intptr_t)(fp))

#endif /* RAMCAST_DREAMCAST_FILE_H */
