#ifndef PS2_FILEIO_H
#define PS2_FILEIO_H

#include <stdint.h>

#define PS2_FIO_RDONLY   0x0001
#define PS2_FIO_SEEK_SET 0
#define PS2_FIO_SEEK_CUR 1
#define PS2_FIO_SEEK_END 2
#define PS2_FIO_XFER     (16 * 1024)

int  ps2_fio_init(void);
int  ps2_fio_ready(void);

int  ps2_fio_open(const char *path, int mode);
int  ps2_fio_close(int fd);
int  ps2_fio_read(int fd, void *buf, int n);
int  ps2_fio_lseek(int fd, int off, int whence);

int  ps2_fio_read_at(int fd, int off, void *buf, int n);

int  ps2_fio_open_cdrom(const char *rel);

#endif /* PS2_FILEIO_H */
