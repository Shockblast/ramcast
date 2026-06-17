#ifndef RAMCAST_LINUX_FILE_H
#define RAMCAST_LINUX_FILE_H

#include <stdio.h>

#define RAMCAST_FILE_OPEN(path, mode)    ((void *)fopen(path, mode))
#define RAMCAST_FILE_READ(buf, size, fp) fread(buf, 1, size, (FILE *)(fp))
#define RAMCAST_FILE_CLOSE(fp)           fclose((FILE *)(fp))
#define RAMCAST_FILE_VALID(fp)           ((fp) != NULL)
#define RAMCAST_FILE_TOTAL(fp)           ({ FILE *_f = (FILE *)(fp); long pos = ftell(_f); fseek(_f, 0, SEEK_END); long total = ftell(_f); fseek(_f, pos, SEEK_SET); (size_t)total; })

#endif /* RAMCAST_LINUX_FILE_H */
