#ifndef RAMCAST_DREAMCAST_FILE_H
#define RAMCAST_DREAMCAST_FILE_H

#include <kos/fs.h>

#define RAMCAST_FILE_OPEN(path, mode)    fs_open(path, 0)
#define RAMCAST_FILE_READ(buf, size, fp) fs_read(fp, buf, 1, size)
#define RAMCAST_FILE_CLOSE(fp)           fs_close(fp)
#define RAMCAST_FILE_TOTAL(fp)           fs_total(fp)

#endif /* RAMCAST_DREAMCAST_FILE_H */
