#ifndef RAMCAST_LINUX_FILE_H
#define RAMCAST_LINUX_FILE_H

#include <stdio.h>

#define RAMCAST_FILE_OPEN(path, mode)    fopen(path, mode)
#define RAMCAST_FILE_READ(buf, size, fp) fread(buf, 1, size, fp)
#define RAMCAST_FILE_CLOSE(fp)          fclose(fp)
#define RAMCAST_FILE_TOTAL(fp)          ({ long pos = ftell(fp); fseek(fp, 0, SEEK_END); long total = ftell(fp); fseek(fp, pos, SEEK_SET); (size_t)total; })

#endif /* RAMCAST_LINUX_FILE_H */
